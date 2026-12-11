#include "interfacebackend.h"
#include "gpuguard.h"

#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <memory>
#include <rhi/qrhi.h>

namespace interfacebackend {

namespace {
bool g_software = false;
QString g_rasterizer;

// A CPU rasterizer, or a virtual machine's GPU, which draws the interface
// no better (gpuguard keeps the one list of both).
bool looksLikeCpu(const QRhiDriverInfo &info)
{
    return gpuguard::isUnfitDevice(QString::fromUtf8(info.deviceName), info.deviceType == QRhiDriverInfo::CpuDevice);
}
}

QString cpuRasterizer()
{
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
        return {};
    // The surface outlives the device made on it.
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QRhi> rhi;
#if defined(Q_OS_WIN)
    // Qt Quick's default there; WARP stands in when no driver is installed.
    QRhiD3D11InitParams params;
    rhi.reset(QRhi::create(QRhi::D3D11, &params));
#elif defined(Q_OS_MACOS)
    // Every Mac that runs Qt 6 has a Metal GPU.
    return {};
#elif QT_CONFIG(opengl)
    // OpenGL is Qt Quick's default on Linux; asking costs a context, a few
    // milliseconds.
    surface.reset(QRhiGles2InitParams::newFallbackSurface());
    if (!surface)
        return {};
    QRhiGles2InitParams params;
    params.fallbackSurface = surface.get();
    rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
#endif
    if (!rhi)
        return {};
    const QRhiDriverInfo info = rhi->driverInfo();
    return looksLikeCpu(info) ? QString::fromUtf8(info.deviceName) : QString();
}

void choose(const QString &preference, bool vulkan)
{
    // Set by hand: that's what the person wants (or a test needs).
    if (!qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND") || !qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")) {
        g_software = qEnvironmentVariable("QT_QUICK_BACKEND") == QLatin1String("software");
        return;
    }
    bool software = preference == QLatin1String("software") || qEnvironmentVariable("A1EDIT_GPU") == QLatin1String("off");
    QString cpu;
    // Not when the window moved to Vulkan: the Direct3D 11 or OpenGL device
    // made here is the one that crashed or hung, and its answer says
    // nothing about the device that will draw.
    if (!software && preference != QLatin1String("gpu") && !vulkan) {
        cpu = cpuRasterizer();
        software = !cpu.isEmpty();
    }
    if (software)
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    g_software = software;
    g_rasterizer = cpu;
}

bool software()
{
    return g_software;
}

QString rasterizer()
{
    return g_rasterizer;
}

}

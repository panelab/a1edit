#pragma once

#include <QList>
#include <QString>
#include <QVariantList>

// What graphics hardware this machine has: every adapter's name, IDs, driver
// and memory, read from DXGI on Windows, the kernel's DRM files on Linux and
// Metal on macOS. The compatibility report, the startup log, the crash
// guard's "did the driver change" check and the VRAM budgets all read this
// one list.
namespace gpuinfo {

constexpr quint32 kAmd = 0x1002, kIntel = 0x8086, kNvidia = 0x10de, kApple = 0x106b, kQualcomm = 0x5143,
                  kMicrosoft = 0x1414, kVmware = 0x15ad, kVirtualBox = 0x80ee, kVirtio = 0x1af4, kParallels = 0x1ab8,
                  kQemu = 0x1234;

struct Adapter {
    QString name;
    quint32 vendorId = 0;
    quint32 deviceId = 0;
    QString driver;         // the driver's name and version, as far as the system tells
    qint64 dedicatedMb = -1; // its own memory; -1 unknown
    qint64 sharedMb = -1;    // system memory it may draw from; -1 unknown
    bool integrated = false; // shares system memory (iGPU, APU, Apple Silicon)
    bool software = false;   // a CPU rasterizer (WARP)
    bool virtualGpu = false; // a virtual machine's adapter

    // What it can really use: its own memory, plus the shared part when it
    // is integrated. -1 when nothing is known.
    qint64 usableMb() const;
    QString vendorName() const;
    QString describe() const; // one line for the log
};

// Dedicated memory at or below this marks integrated graphics.
constexpr qint64 kIntegratedMaxMb = 1024;

// Preferences > Graphics > GPU ("10de:1f06", vendor and device in hex): the
// environment that makes Qt and the GPU drivers pick that adapter, set
// before any window or device exists. Direct3D by its DXGI index; OpenGL
// on Linux through the Mesa and NVIDIA offload variables. Vulkan's index
// is main()'s to set (it has the instance). Variables already set by hand
// are left alone. Returns the adapter's name, empty when it isn't here.
QString prefer(const QString &id);

// The machine's adapters, read once and kept. Any thread; the first call
// can take a moment (nvidia-smi on Linux), so not on the GUI thread.
QList<Adapter> adapters();
// Linux: the adapters under a DRM folder (tests pass their own).
QList<Adapter> readDrm(const QString &drmRoot, bool askNvidia, double ramGb);

// The adapter Qt Quick draws the interface with, told by main() at the
// first frame (QRhiDriverInfo's IDs and name).
void setDrawing(quint32 vendorId, quint32 deviceId, const QString &name);
// That adapter's entry; when it isn't known (yet), the one with the most
// usable memory. An empty name when there is no adapter at all.
Adapter drawing();
bool drawingKnown();

// "vendor:device:driver" of every real adapter: differs after a driver
// update or a change of card, so the crash guard can lift its blocks.
QString signature();

// The vendor IDs of the real adapters, read without the slow parts (no
// nvidia-smi): which GPU encoders and decoders are worth trying at all.
// Empty when the system tells nothing.
QList<quint32> vendorIds();

// The adapters for QML and the report: {name, vendor, driver, dedicatedMb,
// sharedMb, integrated, drawing}.
QVariantList toVariant();

bool isVirtualVendor(quint32 vendorId);
// The Radeon Vega iGPUs of Ryzen 2000G-5000G and 2000U-5000U (Raven Ridge,
// Picasso, Renoir, Lucienne, Cezanne): Direct3D 11 starts on them and then
// never finishes a frame (the interface hung at its first, an export's first
// offscreen frame waited out its 60 s), while Vulkan runs. The adapter's
// PCI ids (whatever memory the firmware gives the chip); the machine's
// first adapter for vulkanBeforeDirect3D11().
bool hangsOnDirect3D11(quint32 vendorId, quint32 deviceId);
// Windows: whether to draw through Vulkan before Direct3D 11, for the
// first adapter (the one Windows draws the desktop on). A1EDIT_D3D11=on
// keeps Direct3D 11 first.
bool vulkanBeforeDirect3D11();
QString vendorNameOf(quint32 vendorId);

}

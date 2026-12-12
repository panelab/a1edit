#include "gpuinfo.h"
#include "apppaths.h"
#include "settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QOperatingSystemVersion>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dxgi.h>
#endif

namespace gpuinfo {

#if defined(Q_OS_MACOS)
QList<Adapter> readMetal(); // gpuinfo_mac.mm
#endif

namespace {

QMutex &lock()
{
    static QMutex mutex;
    return mutex;
}

struct Drawing {
    bool known = false;
    quint32 vendorId = 0, deviceId = 0;
    QString name;
};

Drawing &drawingState()
{
    static Drawing state;
    return state;
}

#if defined(Q_OS_LINUX)
// nvidia-smi's memory totals, one per card. It takes up to a few seconds
// and its answer only changes with the driver, so it is kept on disk
// beside the driver's version string.
QList<qint64> nvidiaMemoryMb(const QString &driverVersion)
{
    const QString cacheFile = apppaths::writable(QStandardPaths::CacheLocation) + "/nvidia-memory.json";
    if (!driverVersion.isEmpty()) {
        QFile file(cacheFile);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
            if (kept.value("driver").toString() == driverVersion) {
                QList<qint64> mb;
                for (const QJsonValue value : kept.value("mb").toArray())
                    mb.append(value.toInteger());
                if (!mb.isEmpty())
                    return mb;
            }
        }
    }
    QList<qint64> mb;
    if (Settings::findProgram({"nvidia-smi"}).isEmpty())
        return mb;
    QProcess smi;
    smi.start("nvidia-smi", {"--query-gpu=memory.total", "--format=csv,noheader,nounits"});
    if (!smi.waitForFinished(3000)) {
        smi.kill();
        smi.waitForFinished(500);
        return mb;
    }
    for (const QByteArray &line : smi.readAllStandardOutput().split('\n'))
        if (bool ok = false; line.trimmed().toLongLong(&ok), ok)
            mb.append(line.trimmed().toLongLong());
    if (!mb.isEmpty() && !driverVersion.isEmpty()) {
        QJsonArray list;
        for (qint64 value : mb)
            list.append(value);
        QDir().mkpath(QFileInfo(cacheFile).absolutePath());
        QSaveFile file(cacheFile);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(QJsonObject{{"driver", driverVersion}, {"mb", list}}).toJson(QJsonDocument::Compact));
            file.commit();
        }
    }
    return mb;
}

QString nvidiaDriverVersion()
{
    QFile file("/proc/driver/nvidia/version");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    static const QRegularExpression version(R"(Kernel Module(?: for \w+)?\s+(\d+(?:\.\d+)+))");
    const QString text = QString::fromLatin1(file.readAll());
    const QRegularExpressionMatch m = version.match(text);
    return m.hasMatch() ? m.captured(1) : text.section('\n', 0, 0).trimmed();
}
#endif

QList<Adapter> readMachine()
{
#if defined(Q_OS_LINUX)
    return readDrm(QStringLiteral("/sys/class/drm"), true, Settings::installedRamGb());
#elif defined(Q_OS_WIN)
    QList<Adapter> found;
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return found;
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc;
        if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            Adapter a;
            a.name = QString::fromWCharArray(desc.Description).trimmed();
            a.vendorId = desc.VendorId;
            a.deviceId = desc.DeviceId;
            a.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            a.virtualGpu = isVirtualVendor(a.vendorId);
            a.dedicatedMb = qint64(desc.DedicatedVideoMemory / (1024 * 1024));
            a.sharedMb = qint64(desc.SharedSystemMemory / (1024 * 1024));
            // Integrated graphics of any make (Intel UHD and Iris, Ryzen's
            // Radeon, Qualcomm Adreno) and virtual adapters reserve a small
            // slice or nothing at all, and use system memory beyond it.
            // Ryzen Vega APUs may be given 2 GB of their own by the firmware:
            // known by their ids (they count system memory as theirs too).
            a.integrated = !a.software && (a.dedicatedMb <= kIntegratedMaxMb || hangsOnDirect3D11(a.vendorId, a.deviceId));
            LARGE_INTEGER version{};
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version)))
                a.driver = QStringLiteral("%1.%2.%3.%4").arg(HIWORD(version.HighPart)).arg(LOWORD(version.HighPart))
                               .arg(HIWORD(version.LowPart)).arg(LOWORD(version.LowPart));
            found.append(a);
        }
        adapter->Release();
    }
    factory->Release();
    return found;
#elif defined(Q_OS_MACOS)
    return readMetal();
#else
    return {};
#endif
}

}

qint64 Adapter::usableMb() const
{
    if (dedicatedMb < 0 && sharedMb < 0)
        return -1;
    qint64 mb = qMax<qint64>(0, dedicatedMb);
    if (integrated)
        mb += qMax<qint64>(0, sharedMb);
    return mb;
}

QString vendorNameOf(quint32 vendorId)
{
    switch (vendorId) {
    case kAmd: return QStringLiteral("AMD");
    case kIntel: return QStringLiteral("Intel");
    case kNvidia: return QStringLiteral("NVIDIA");
    case kApple: return QStringLiteral("Apple");
    case kQualcomm: return QStringLiteral("Qualcomm");
    case kMicrosoft: return QStringLiteral("Microsoft");
    case kVmware: return QStringLiteral("VMware");
    case kVirtualBox: return QStringLiteral("VirtualBox");
    case kVirtio: return QStringLiteral("virtio");
    case kParallels: return QStringLiteral("Parallels");
    case kQemu: return QStringLiteral("QEMU");
    default: return vendorId ? QStringLiteral("0x%1").arg(vendorId, 4, 16, QLatin1Char('0')) : QString();
    }
}

bool hangsOnDirect3D11(quint32 vendorId, quint32 deviceId)
{
    // By id alone: these are APU-only chips, and the firmware may give
    // them more than kIntegratedMaxMb of their own (2 GB on a ZenBook
    // UX434DA's 3700U), which read them as discrete and kept Direct3D 11.
    return vendorId == kAmd && QList<quint32>{0x15d8, 0x15dd, 0x1636, 0x1638, 0x164c, 0x15e7}.contains(deviceId);
}

bool vulkanBeforeDirect3D11()
{
    const QString d3d11 = qEnvironmentVariable("A1EDIT_D3D11").trimmed().toLower();
    if (d3d11 == QLatin1String("on") || d3d11 == QLatin1String("1"))
        return false;
    const Adapter first = adapters().value(0);
    return hangsOnDirect3D11(first.vendorId, first.deviceId);
}

bool isVirtualVendor(quint32 vendorId)
{
    return vendorId == kVmware || vendorId == kVirtualBox || vendorId == kVirtio || vendorId == kParallels
        || vendorId == kQemu || vendorId == kMicrosoft;
}

QString Adapter::vendorName() const
{
    return vendorNameOf(vendorId);
}

QString Adapter::describe() const
{
    const auto mb = [](qint64 value) { return value < 0 ? QStringLiteral("?") : QString::number(value); };
    QStringList kind;
    if (software)
        kind << QStringLiteral("software");
    if (virtualGpu)
        kind << QStringLiteral("virtual");
    if (integrated)
        kind << QStringLiteral("integrated");
    return QStringLiteral("%1 [%2:%3] driver %4, dedicated %5 MB, shared %6 MB%7")
        .arg(name.isEmpty() ? vendorName() : name)
        .arg(vendorId, 4, 16, QLatin1Char('0')).arg(deviceId, 4, 16, QLatin1Char('0'))
        .arg(driver.isEmpty() ? QStringLiteral("?") : driver, mb(dedicatedMb), mb(sharedMb),
             kind.isEmpty() ? QString() : QStringLiteral(" (") + kind.join(QStringLiteral(", ")) + QLatin1Char(')'));
}

QList<Adapter> readDrm(const QString &drmRoot, bool askNvidia, double ramGb)
{
    QList<Adapter> found;
#if defined(Q_OS_LINUX)
    const QDir drm(drmRoot);
    QList<int> nvidiaCards;
    for (const QString &card : drm.entryList({"card*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (card.contains('-'))
            continue; // a connector (card0-HDMI-A-1), not a GPU
        const QString device = drm.filePath(card + "/device/");
        const auto readText = [&](const QString &name) -> QByteArray {
            QFile f(device + name);
            return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed() : QByteArray();
        };
        const auto readMb = [&](const QString &name) -> qint64 {
            const QByteArray text = readText(name);
            return text.isEmpty() ? -1 : text.toLongLong() / (1024 * 1024);
        };
        Adapter a;
        a.vendorId = readText("vendor").toUInt(nullptr, 16);
        a.deviceId = readText("device").toUInt(nullptr, 16);
        const QString driver = QFileInfo(QFile::symLinkTarget(device + "driver")).fileName();
        a.name = a.vendorName().isEmpty() ? card : a.vendorName() + QLatin1Char(' ') + QStringLiteral("%1").arg(a.deviceId, 4, 16, QLatin1Char('0'));
        a.virtualGpu = isVirtualVendor(a.vendorId);
        a.driver = driver.isEmpty() ? QString() : driver + QLatin1Char(' ') + QSysInfo::kernelVersion();
        // amdgpu and radeon: the card's VRAM, and the system memory it may
        // map through GTT. An APU (Ryzen G) reserves only a little VRAM
        // (often 512 MB) and draws from GTT.
        a.dedicatedMb = readMb("mem_info_vram_total");
        a.sharedMb = readMb("mem_info_gtt_total");
        if (a.dedicatedMb >= 0 && a.dedicatedMb <= kIntegratedMaxMb && a.sharedMb > 0)
            a.integrated = true;
        // Intel discrete (DG1, Arc): i915's local memory; xe lists it per tile.
        qint64 local = readMb("lmem_total_bytes");
        for (const QString &tile : QDir(device).entryList({"tile*"}, QDir::Dirs))
            for (const QString &region : QDir(device + tile).entryList({"vram*"}, QDir::Dirs)) {
                const qint64 size = readMb(tile + "/" + region + "/size");
                if (size > 0)
                    local = qMax<qint64>(0, local) + size;
            }
        if (local > 0)
            a.dedicatedMb = qMax(a.dedicatedMb, local);
        // Intel integrated (i915 or xe without local memory) has no file to
        // read: the driver lets it take up to half the system's memory.
        if (a.vendorId == kIntel && a.dedicatedMb < 0 && ramGb > 0) {
            a.integrated = true;
            a.dedicatedMb = 0;
            a.sharedMb = qint64(ramGb * 1024 / 2);
        }
        if (driver == QLatin1String("nvidia")) {
            a.driver = QStringLiteral("nvidia ") + nvidiaDriverVersion();
            nvidiaCards.append(int(found.size()));
        }
        found.append(a);
    }
    // The NVIDIA driver has no memory file; nvidia-smi knows.
    bool unknown = false;
    for (int index : std::as_const(nvidiaCards))
        unknown |= found[index].dedicatedMb < 0;
    const bool noneKnown = std::none_of(found.cbegin(), found.cend(), [](const Adapter &a) { return a.usableMb() >= 0; });
    if (askNvidia && (unknown || (noneKnown && drmRoot == QLatin1String("/sys/class/drm")))) {
        const QList<qint64> mb = nvidiaMemoryMb(nvidiaDriverVersion());
        for (int i = 0; i < mb.size(); ++i) {
            if (i < nvidiaCards.size()) {
                found[nvidiaCards[i]].dedicatedMb = mb[i];
            } else if (nvidiaCards.isEmpty()) {
                Adapter a;
                a.name = QStringLiteral("NVIDIA");
                a.vendorId = kNvidia;
                a.driver = QStringLiteral("nvidia ") + nvidiaDriverVersion();
                a.dedicatedMb = mb[i];
                found.append(a);
            }
        }
    }
#else
    Q_UNUSED(drmRoot);
    Q_UNUSED(askNvidia);
    Q_UNUSED(ramGb);
#endif
    return found;
}

QList<Adapter> adapters()
{
    static QMutex readMutex;
    static bool read = false;
    static QList<Adapter> known;
    QMutexLocker locker(&readMutex);
    if (!read) {
        known = readMachine();
        read = true;
    }
    return known;
}

void setDrawing(quint32 vendorId, quint32 deviceId, const QString &name)
{
    QMutexLocker locker(&lock());
    drawingState() = {true, vendorId, deviceId, name};
}

bool drawingKnown()
{
    QMutexLocker locker(&lock());
    return drawingState().known;
}

Adapter drawing()
{
    Drawing wanted;
    {
        QMutexLocker locker(&lock());
        wanted = drawingState();
    }
    const QList<Adapter> all = adapters();
    Adapter best;
    bool matched = false;
    if (wanted.known) {
        for (const Adapter &a : all) {
            // OpenGL gives no IDs, only the renderer string, which carries
            // the vendor's name.
            const bool sameIds = wanted.vendorId && a.vendorId == wanted.vendorId && (!wanted.deviceId || !a.deviceId || a.deviceId == wanted.deviceId);
            const bool sameName = !wanted.vendorId && !a.vendorName().isEmpty() && wanted.name.contains(a.vendorName(), Qt::CaseInsensitive);
            if ((sameIds || sameName) && (!matched || a.usableMb() > best.usableMb())) {
                best = a;
                matched = true;
            }
        }
        if (matched && !wanted.name.isEmpty() && (best.name.isEmpty() || best.name.startsWith(best.vendorName() + QLatin1Char(' '))))
            best.name = wanted.name;
    }
    if (!matched)
        for (const Adapter &a : all)
            if (!a.software && a.usableMb() > best.usableMb())
                best = a;
    if (!matched && best.name.isEmpty() && wanted.known)
        best.name = wanted.name;
    return best;
}

// The IDs and drivers only, without nvidia-smi: main() asks before the
// window, on the GUI thread.
static QList<Adapter> quickList()
{
#if defined(Q_OS_LINUX)
    return readDrm(QStringLiteral("/sys/class/drm"), false, 0);
#else
    return adapters();
#endif
}

QList<quint32> vendorIds()
{
    QList<quint32> ids;
    for (const Adapter &a : quickList())
        if (!a.software && a.vendorId && !ids.contains(a.vendorId))
            ids.append(a.vendorId);
    return ids;
}

QString signature()
{
    QStringList parts;
    const QList<Adapter> list = quickList();
    for (const Adapter &a : list)
        if (!a.software)
            parts << QStringLiteral("%1:%2:%3").arg(a.vendorId, 4, 16, QLatin1Char('0')).arg(a.deviceId, 4, 16, QLatin1Char('0')).arg(a.driver);
#if defined(Q_OS_MACOS)
    // Drivers ship with the system there.
    parts << QOperatingSystemVersion::current().name() + QString::number(QOperatingSystemVersion::current().majorVersion())
                 + QLatin1Char('.') + QString::number(QOperatingSystemVersion::current().minorVersion());
#endif
    parts.sort();
    return parts.join(QLatin1Char('|'));
}

QVariantList toVariant()
{
    const Adapter used = drawing();
    QVariantList list;
    for (const Adapter &a : adapters())
        list.append(QVariantMap{{"name", a.vendorId == used.vendorId && a.deviceId == used.deviceId && !used.name.isEmpty() ? used.name : a.name},
                                {"vendor", a.vendorName()}, {"driver", a.driver},
                                {"dedicatedMb", a.dedicatedMb}, {"sharedMb", a.sharedMb}, {"integrated", a.integrated},
                                {"software", a.software}, {"virtual", a.virtualGpu},
                                {"drawing", drawingKnown() && a.vendorId == used.vendorId && a.deviceId == used.deviceId}});
    return list;
}

}

namespace gpuinfo {
QString prefer(const QString &id)
{
    bool vendorOk = false, deviceOk = false;
    const quint32 vendor = id.section(QLatin1Char(':'), 0, 0).toUInt(&vendorOk, 16);
    const quint32 device = id.section(QLatin1Char(':'), 1, 1).toUInt(&deviceOk, 16);
    if (!vendorOk || !deviceOk)
        return {};
#if defined(Q_OS_WIN)
    // The index QRhi's Direct3D backends take (QT_D3D_ADAPTER_INDEX) is
    // DXGI's own enumeration order.
    QString name;
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return {};
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT i = 0; name.isEmpty() && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc;
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == vendor && desc.DeviceId == device
            && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            name = QString::fromWCharArray(desc.Description).trimmed();
            if (qEnvironmentVariableIsEmpty("QT_D3D_ADAPTER_INDEX"))
                qputenv("QT_D3D_ADAPTER_INDEX", QByteArray::number(int(i)));
        }
        adapter->Release();
    }
    factory->Release();
    return name;
#elif defined(Q_OS_LINUX)
    for (const Adapter &a : quickList()) {
        if (a.vendorId != vendor || a.deviceId != device)
            continue;
        if (vendor == kNvidia) {
            // NVIDIA's driver renders for another GPU's display on request.
            if (qEnvironmentVariableIsEmpty("__NV_PRIME_RENDER_OFFLOAD")) {
                qputenv("__NV_PRIME_RENDER_OFFLOAD", "1");
                qputenv("__GLX_VENDOR_LIBRARY_NAME", "nvidia");
                qputenv("__VK_LAYER_NV_optimus", "NVIDIA_only");
            }
        } else if (qEnvironmentVariableIsEmpty("DRI_PRIME")) {
            // Mesa takes the adapter by its PCI IDs.
            qputenv("DRI_PRIME", id.toLatin1());
        }
        return a.name.isEmpty() ? a.vendorName() : a.name;
    }
    return {};
#else
    Q_UNUSED(vendor)
    Q_UNUSED(device)
    return {}; // macOS picks; a Mac with two GPUs switches them itself
#endif
}
}

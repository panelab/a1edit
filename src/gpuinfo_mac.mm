#include "gpuinfo.h"

#include <QOperatingSystemVersion>
#import <Metal/Metal.h>

// The Mac's GPUs from Metal: what each may use (recommendedMaxWorkingSetSize)
// and whether that memory is the system's own (Apple Silicon, Intel Iris).
namespace gpuinfo {

QList<Adapter> readMetal()
{
    QList<Adapter> found;
    @autoreleasepool {
        NSArray<id<MTLDevice>> *devices = MTLCopyAllDevices();
        for (id<MTLDevice> device in devices) {
            Adapter a;
            a.name = QString::fromNSString(device.name);
            const QString lower = a.name.toLower();
            a.vendorId = lower.contains("apple") ? kApple : lower.contains("intel") ? kIntel
                       : lower.contains("amd") || lower.contains("radeon") ? kAmd
                       : lower.contains("nvidia") || lower.contains("geforce") ? kNvidia : 0;
            a.deviceId = quint32(device.registryID & 0xffff);
            a.virtualGpu = lower.contains("paravirtual");
            const QOperatingSystemVersion os = QOperatingSystemVersion::current();
            a.driver = QStringLiteral("Metal, macOS %1.%2").arg(os.majorVersion()).arg(os.minorVersion());
            const qint64 mb = qint64(device.recommendedMaxWorkingSetSize / (1024 * 1024));
            a.integrated = device.hasUnifiedMemory || device.isLowPower;
            if (a.integrated) {
                a.dedicatedMb = 0;
                a.sharedMb = mb;
            } else {
                a.dedicatedMb = mb;
            }
            found.append(a);
        }
    }
    return found;
}

}

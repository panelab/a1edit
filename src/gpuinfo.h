#pragma once
#include <QList>
#include <QString>
#include <QVariantList>
namespace gpuinfo {
constexpr quint32 kAmd = 0x1002, kIntel = 0x8086, kNvidia = 0x10de, kApple = 0x106b, kQualcomm = 0x5143,
                  kMicrosoft = 0x1414, kVmware = 0x15ad, kVirtualBox = 0x80ee, kVirtio = 0x1af4, kParallels = 0x1ab8,
                  kQemu = 0x1234;
struct Adapter {
    QString name;
    quint32 vendorId = 0; quint32 deviceId = 0;
    QString driver;
    qint64 dedicatedMb = -1;
    qint64 sharedMb = -1;
    bool integrated = false;
    bool software = false;
    bool virtualGpu = false;
    qint64 usableMb() const;
    QString vendorName() const;
    QString describe() const;
};
constexpr qint64 kIntegratedMaxMb = 1024;
QString prefer(const QString &id);
QList<Adapter> adapters();
QList<Adapter> readDrm(const QString &drmRoot, bool askNvidia, double ramGb);
void setDrawing(quint32 vendorId, quint32 deviceId, const QString &name);
Adapter drawing();
bool drawingKnown();
QString signature();
QList<quint32> vendorIds();
QVariantList toVariant();
bool isVirtualVendor(quint32 vendorId);
bool hangsOnDirect3D11(quint32 vendorId, quint32 deviceId);
bool vulkanBeforeDirect3D11();
QString vendorNameOf(quint32 vendorId);
}

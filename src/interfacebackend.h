#pragma once
#include <QString>
namespace interfacebackend {
void choose(const QString &preference, bool vulkan = false);
bool software();
QString rasterizer();
QString cpuRasterizer();
}

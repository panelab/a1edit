#pragma once
#include <QImage>
#include <QVariantMap>
namespace colormatch {
QVariantMap wheelsToMatch(const QImage &current, const QImage &reference, bool faces);
double skinShare(const QImage &image);
}

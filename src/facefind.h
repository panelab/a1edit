#pragma once
#include <QImage>
#include <QRectF>
#include <QVector>
namespace facefind {
QVector<QRectF> faces(const QImage &picture);
bool usesCascade();
}

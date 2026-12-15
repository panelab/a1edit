#pragma once
#include <QPainterPath>
#include <QQuickImageProvider>
class IconProvider : public QQuickImageProvider {
public:
    IconProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
    static QPainterPath parsePath(const QString &data);
    static QImage render(const QString &fill, const QString &stroke, double strokeWidth, double cx, double cy, int px, const QColor &color);
};

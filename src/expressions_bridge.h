#pragma once
#include <QObject>
#include <QString>
namespace expressions {
class Bridge : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    Q_INVOKABLE double param(int clipId, const QString &effect, const QString &key, double seconds) const;
    Q_INVOKABLE int layerId(const QString &name) const;
    Q_INVOKABLE QString layerName(int clipId) const;
    Q_INVOKABLE double loop(const QString &type, int side) const;
    Q_INVOKABLE double valueAtTime(double seconds) const;
    Q_INVOKABLE double noise(double x, double seed) const;
};
}

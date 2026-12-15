#pragma once
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <functional>
struct Effect;
struct Layer;
namespace reframe {
bool ready(const QString &file, bool wait);
void onAnalyzed(std::function<void()> callback);
QPointF interest(const QString &file, double seconds, int preset);
void apply(const Effect &effect, double time, double fps, const QString &file, QSizeF frame, bool background, Layer *layer);
}

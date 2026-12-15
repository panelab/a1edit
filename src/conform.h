#pragma once
#include <QString>
namespace conform {
void setOptions(bool nextToMedia, const QString &cacheFolder);
bool enabled();
void setMultithreaded(bool on);
QString fileFor(const QString &path, int rate);
QString ready(const QString &path, int rate);
void request(const QString &path, int rate);
bool make(const QString &path, int rate, const QString &out);
void waitForAll();
}

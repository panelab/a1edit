#pragma once
#include "captionexport.h"
namespace captionimport {
QString detect(const QString &fileName, const QByteArray &data);
QVector<captionexport::Cue> read(const QByteArray &data, const QString &format);
struct Pair { double time; quint8 a, b; };
QVector<captionexport::Cue> decode608(const QVector<Pair> &pairs);
}

#pragma once
#include "videodecoder.h"
#include <QImage>
struct ColorParams;
namespace hdrsoft {
QImage frameToWorking(const VideoFrame &frame, QSize maxSize, int working, const hdr::ToneMap &map);
QImage sdrToWorking(const QImage &sdr, int working, bool keep = false);
QColor colorToWorking(const QColor &sdr, int working);
void grade(QImage &image, const ColorParams &color, int working);
QImage toOutput(const QImage &image, int working, int output, const hdr::ToneMap &map);
}

#pragma once

#include "videodecoder.h"

#include <QImage>

struct ColorParams;

// True HDR in the software renderer (A1 147): an HDR sequence composites in
// its working space (PQ or HLG code values, Rec. 2020, SDR white at HDR
// Graphics White) in 16 bits a channel, as the GPU does in half floats, so
// highlights above graphics white survive to an HDR export, and the
// monitors' SDR is tone-mapped once at the end, from the whole picture.
//
// The pictures here are QImage::Format_RGBA64_Premultiplied unless said.
namespace hdrsoft {

// A decoded frame in the working transfer (its own HDR transfer passes as
// is; another HDR one is converted through light; SDR and camera log are
// lifted to graphics white).
QImage frameToWorking(const VideoFrame &frame, QSize maxSize, int working, const hdr::ToneMap &map);
// Any SDR picture (titles, stills, nests made in SDR) lifted into it.
// `keep`: the picture is shown again (a title, a caption): the lifted copy
// is remembered by its cache key, so the next frames don't redo it.
QImage sdrToWorking(const QImage &sdr, int working, bool keep = false, const hdr::ToneMap &map = {});
// An SDR color lifted into it (solids).
QColor colorToWorking(const QColor &sdr, int working, const hdr::ToneMap &map = {});
// Lumetri and the other color effects on a picture in the working space:
// Basic Correction on light relative to HDR White as fx.frag's grade()
// does, HDR Specular and HDR Peak on what's above it.
void grade(QImage &image, const ColorParams &color, int working);
// The composite to `output`: 0 SDR Rec. 709 (tone-mapped by `map`), an HDR
// transfer otherwise. Straight alpha, Format_RGBA64.
// Hand the picture over (std::move, a temporary) and its memory is reused.
QImage toOutput(QImage image, int working, int output, const hdr::ToneMap &map);
// A row of a PQ or HLG frame's 16-bit RGBA to 8-bit Rec. 709: hdr::toSdr
// from tables, several pixels at a time.
void showRow(const quint16 *in, uchar *out, int width, int transfer, const hdr::ToneMap &map);

}

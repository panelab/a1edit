#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

// Camera cards read as clips, as Premiere's Media Browser does: a folder
// that holds a card's structure brings in its clips, not the files they're
// made of.
//
//  - P2 (CONTENTS/CLIP, VIDEO, AUDIO): each clip is an OP-Atom video file
//    and one file per audio channel, tied together by the clip's XML; a
//    shot the camera split across files (spanned, the XML's Connection)
//    is one clip. These are joined into one file (a stream copy, nothing
//    re-encoded) before they import.
//  - XDCAM HD and XAVC-I (XDROOT/Clip or Clip, MXF OP1a), XDCAM EX
//    (BPAV/CLPR/<clip>/<clip>.MP4) and XAVC S / HS (PRIVATE/M4ROOT/CLIP):
//    each clip is one self-contained file and imports as it is.
namespace cards {

struct Clip {
    QString name;               // the camera's clip name (the first span's)
    QString kind;               // "p2", "xdcam", "xdcamEx", "xavc"
    QStringList video;          // the spans in order (one for most clips)
    QList<QStringList> audio;   // P2: per channel, the spans in order
    // One file with everything in it: imports without joining.
    bool selfContained() const { return video.size() == 1 && audio.isEmpty(); }
};

// The card `folder` is (or holds at its top), or empty when it isn't one.
QString cardRoot(const QString &folder);
QVector<Clip> scan(const QString &root);

// The ffmpeg arguments that join a clip into `output` (MOV), with the
// concat lists they read written into `listFolder`; empty if they can't be.
QStringList joinArguments(const Clip &clip, const QString &output, const QString &listFolder);

} // namespace cards

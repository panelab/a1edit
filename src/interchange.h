#pragma once
#include "timelinestate.h"
#include <QHash>
#include <QString>
namespace interchange {
QString edl(const QString &title, const TimelineState &state, int videoTrack = -1);
QString fcpXml(const SequenceSet &set, int root, const QHash<int, QString> &names);
struct Placement {
    bool video = true;
    int track = 1;
    QString name;
    QString reel;
    QString path;
    qint64 sourceIn = 0, sourceOut = 0;
    qint64 recordIn = 0, recordOut = 0;
    qint64 transIn = 0;
    double speed = 1;
    bool reverse = false;
    bool enabled = true;
};
struct Imported {
    QString title;
    double fps = 0;
    QVector<Placement> clips;
    QVector<Marker> markers;
    QString error;
};
Imported parseEdl(const QString &text, double fps);
Imported parseFcpXml(const QByteArray &xml);
qint64 timecodeFrames(const QString &timecode, double fps, bool dropFrame = false);
QString markersCsv(const TimelineState &state);
QString markersHtml(const QString &title, const TimelineState &state);
}

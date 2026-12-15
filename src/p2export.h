#pragma once
#include <QDateTime>
#include <QString>
#include <QStringList>
namespace p2 {
struct Clip {
    QString name;
    QString userName;
    qint64 frames = 0;
    int fpsNum = 30000;
    int fpsDen = 1001;
    bool interlaced = true;
    int height = 1080;
    QString startTimecode = "00:00:00:00";
    int bitsPerSample = 24;
    QDateTime created;
};
QString clipName(const QString &seed);
bool makeFolders(const QString &root);
QString videoPath(const QString &root, const QString &clip);
QString audioPath(const QString &root, const QString &clip, int channel);
struct Range {
    qint64 offset = -1;
    qint64 size = 0;
};
Range essenceRange(const QString &mxf);
QByteArray clipXml(const QString &root, const Clip &clip, int audioChannels);
bool finish(const QString &root, const Clip &clip, int audioChannels, QString *error);
}

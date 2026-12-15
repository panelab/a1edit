#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>
namespace cards {
struct Clip {
    QString name;
    QString kind;
    QStringList video;
    QList<QStringList> audio;
    bool selfContained() const { return video.size() == 1 && audio.isEmpty(); }
};
QString cardRoot(const QString &folder);
QVector<Clip> scan(const QString &root);
QStringList joinArguments(const Clip &clip, const QString &output, const QString &listFolder);
}

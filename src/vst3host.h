#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
struct EffectDef;
class AudioNode;
namespace vst3 {
struct Plugin {
    QString bundle;
    QString binary;
    QString cid;
    QString name;
    QString vendor;
    QString version;
    QString subCategory;
    int audioIn = 2;
    int audioOut = 2;
    int latencySamples = 0;
};
struct Failure {
    QString bundle;
    QString reason;
};
QStringList folders(const QStringList &extra);
QVector<EffectDef> scan(const QStringList &folders, QVector<Plugin> *found = nullptr);
bool isPlugin(const QString &type);
bool isMissing(const QString &type);
std::unique_ptr<AudioNode> makeNode(const QString &type);
QVector<Plugin> known();
QVector<Failure> failures();
}

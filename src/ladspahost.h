#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
struct EffectDef;
class AudioNode;
namespace ladspa {
struct Plugin {
    QString file;
    unsigned long id = 0;
    QString label;
    QString name;
    QString maker;
    int audioIn = 0, audioOut = 0;
};
QStringList folders(const QStringList &extra);
QVector<EffectDef> scan(const QStringList &folders, QVector<Plugin> *found = nullptr);
bool isPlugin(const QString &type);
std::unique_ptr<AudioNode> makeNode(const QString &type);
QVector<Plugin> known();
}

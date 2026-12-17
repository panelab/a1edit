#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

struct EffectDef;
class AudioNode;

// #108: Third-party VST3 audio effect discovery, safe scanning, hosting, and
// stable CID identity (instruments & MIDI plug-ins are excluded).
namespace vst3 {

struct Plugin {
    QString bundle;   // path to .vst3 bundle
    QString binary;   // resolved native library inside bundle (if present)
    QString cid;      // stable 32-hex VST3 class ID
    QString name;
    QString vendor;
    QString version;
    QString subCategory;
    int audioIn = 2;
    int audioOut = 2;
    int latencySamples = 0;
    bool useFirstClass = false; // a bundle with no moduleinfo.json
};

struct Failure {
    QString bundle;
    QString reason;
};

// Standard VST3 locations for Linux/macOS/Windows + VST3_PATH + extra manager folders.
QStringList folders(const QStringList &extra);
// Safely scans `.vst3` bundles in `folders`; records failed bundles in failures().
QVector<EffectDef> scan(const QStringList &folders, QVector<Plugin> *found = nullptr);
bool isPlugin(const QString &type);
bool isMissing(const QString &type);
std::unique_ptr<AudioNode> makeNode(const QString &type);
QVector<Plugin> known();
QVector<Failure> failures();

} // namespace vst3

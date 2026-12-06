#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

struct Effect;
struct EffectDef;

// OpenFX image effect plug-ins (the open standard Resolve, Nuke, Natron and
// Vegas host): .ofx binaries in .ofx.bundle folders, found in
// OFX_PLUGIN_PATH, the system's OFX folder (/usr/OFX/Plugins, C:\Program
// Files\Common Files\OFX\Plugins, /Library/OFX/Plugins) and ~/OFX/Plugins.
// Each filter (or general) context effect becomes "ofx:<identifier>" under
// Video Effects > OpenFX > <its grouping>; its double, integer, boolean,
// choice, 2D and color parameters become the effect's (strings and custom
// ones keep their defaults). Rendering is on the CPU, 8-bit or float as the
// plug-in asks, on the clip's picture before the built-in effects; each
// plug-in renders one frame at a time (one instance, guarded).
namespace ofx {

struct Plugin {
    QString file;       // the .ofx binary
    QString identifier; // reverse domain name
    QString label;
    QString grouping;
    QString context;    // the context it runs in: "OfxImageEffectContextFilter" or "...General"
    bool floatOnly = false;
};

QStringList folders();
// Loads and describes the plug-ins in `folders` (once each); returns the
// definitions of those not seen before.
QVector<EffectDef> scan(const QStringList &folders);
bool isPlugin(const QString &type);
// Every plug-in described so far.
QVector<Plugin> known();
// Runs the plug-in behind `effect` over `image` (premultiplied RGBA8888)
// at source frame `time`; false (the image untouched) when it can't.
bool render(const Effect &effect, QImage &image, double time, double fps);

// Managing plug-ins (Premiere's handling of incompatible plug-ins). A
// plug-in binary runs in this process, so one that crashes takes A1Edit
// down: its load and its first render are marked in a small state file
// while they run, and a mark left by a process that is gone names the
// plug-in that crashed. That one is switched off from then on, and every
// switched-off binary is skipped when scanning (its effects then show as
// "will not render" in projects). Turning one back on loads it at once;
// turning one off takes effect at the next launch (a loaded plug-in can't
// be unloaded safely).
struct Binary {
    QString file;
    QString name;       // the bundle's name
    QStringList labels; // its effects, when loaded
    bool enabled = true;
    bool crashed = false; // switched off because it crashed A1Edit
    bool loaded = false;
};
// Every .ofx binary in `folders`, loaded or not.
QVector<Binary> binaries(const QStringList &folders);
// Switches a binary on or off; switching on loads it now and returns the
// definitions it adds (also when it was off because it crashed).
QVector<EffectDef> setEnabled(const QString &file, bool enabled);
bool isEnabled(const QString &file);
// The plug-in found to have crashed the last session (once; empty after).
QString takeCrashed();
// The state file (in the state folder, named after the application, so the
// test binary keeps its own). Tests point it elsewhere.
QString stateFile();
void setStateFile(const QString &path);

}

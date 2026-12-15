#pragma once
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>
struct Effect;
struct EffectDef;
namespace ofx {
struct Plugin {
    QString file;
    QString identifier;
    QString label;
    QString grouping;
    QString context;
    bool floatOnly = false;
};
QStringList folders();
QVector<EffectDef> scan(const QStringList &folders);
bool isPlugin(const QString &type);
QVector<Plugin> known();
bool render(const Effect &effect, QImage &image, double time, double fps);
struct Binary {
    QString file;
    QString name;
    QStringList labels;
    bool enabled = true;
    bool crashed = false;
    bool loaded = false;
};
QVector<Binary> binaries(const QStringList &folders);
QVector<EffectDef> setEnabled(const QString &file, bool enabled);
bool isEnabled(const QString &file);
QString takeCrashed();
QString stateFile();
void setStateFile(const QString &path);
}

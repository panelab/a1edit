#pragma once
#include <QDir>
#include <QStandardPaths>
namespace apppaths {
inline QString writable(QStandardPaths::StandardLocation type) {
    const QString root = qEnvironmentVariable("A1EDIT_HOME");
    if (root.isEmpty()) return QStandardPaths::writableLocation(type);
    QString name;
    switch (type) {
    case QStandardPaths::GenericConfigLocation: name = "config"; break;
    case QStandardPaths::GenericCacheLocation: name = "cache"; break;
    case QStandardPaths::GenericStateLocation: name = "state"; break;
    case QStandardPaths::GenericDataLocation: name = "data"; break;
    case QStandardPaths::AppDataLocation: name = "appdata"; break;
    case QStandardPaths::DocumentsLocation: name = "Documents"; break;
    case QStandardPaths::MusicLocation: name = "Music"; break;
    default: name = "other"; break;
    }
    const QString path = root + "/" + name;
    QDir().mkpath(path);
    return path;
}
}

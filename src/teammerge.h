#pragma once
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>
#include <QVector>
namespace teammerge {
struct Conflict {
    QString path;
    QString label;
    QString kind;
    QJsonValue base, mine, theirs;
};
struct Result {
    QJsonObject merged;
    QVector<Conflict> conflicts;
};
Result merge(const QJsonObject &base, const QJsonObject &mine, const QJsonObject &theirs, const QHash<QString, QString> &choices = {});
QStringList describeChanges(const QJsonObject &before, const QJsonObject &after);
QList<int> changedSequences(const QJsonObject &before, const QJsonObject &after);
}

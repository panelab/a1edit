#pragma once
#include "timelinestate.h"
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>
namespace datatemplate {
struct Table {
    QStringList columns;
    QVector<QStringList> rows;
    QStringList types;
    QString error;
};
Table parse(const QString &text, bool tabs);
Table read(const QString &path);
QString columnType(const QVector<QStringList> &rows, int column);
struct Field {
    QString name;
    QString kind;
    int layer = -1;
    QString key;
    bool param = false;
};
QVector<Field> fields(const Clip &clip);
QVariant value(const Clip &clip, const Field &field);
bool apply(Clip &clip, const Field &field, const QString &text);
QHash<QString, int> resolve(const QVector<Field> &fields, const Table &table, const QVariantMap &mapping);
QJsonArray chartLayers(const QStringList &labels, const QVector<double> &values, bool line, int width, int height);
}

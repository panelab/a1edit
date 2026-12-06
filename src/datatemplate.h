#pragma once

#include "timelinestate.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

// Data-driven graphics (Premiere 25's data-driven Motion Graphics
// templates): a CSV or TSV spreadsheet whose columns fill a graphic's
// fields, one graphic per row or one row for a graphic, and charts drawn
// from a column of numbers.
namespace datatemplate {

// A spreadsheet: its header row, the rows under it, and each column's type
// ("text", "number" or "color": every filled cell a number, or a #RRGGBB
// color, else text).
struct Table {
    QStringList columns;
    QVector<QStringList> rows;
    QStringList types;
    QString error;
};
// Reads CSV (quoted cells, "" for a quote) or TSV (a tab in the header, or
// a .tsv/.tab file). At most 10000 rows and 200 columns.
Table parse(const QString &text, bool tabs);
Table read(const QString &path);
QString columnType(const QVector<QStringList> &rows, int column);

// A graphic's fields, from its layers: a text layer gives its text, color
// and size; a shape its color, width and height; an image layer its media
// (Media Replacement). Named after the layer (its own name, else its text
// or kind), unique within the graphic.
struct Field {
    QString name;
    QString kind; // "text", "color", "number", "media"
    int layer = -1; // index into the clip's effects
    QString key;    // the layer's string or param it writes
    bool param = false;
};
QVector<Field> fields(const Clip &clip);
// The field's value now (number for params, string otherwise).
QVariant value(const Clip &clip, const Field &field);
// Writes a value into the field's layer; false when it can't take it (a
// number that isn't one, a color that isn't one).
bool apply(Clip &clip, const Field &field, const QString &text);

// Which column fills each field: the explicit `mapping` (field -> column
// name) where given, else a column of the field's name (case and spaces
// ignored). Fields with no column are left out.
QHash<QString, int> resolve(const QVector<Field> &fields, const Table &table, const QVariantMap &mapping);

// A chart's layers (Effect JSON, for Timeline::addGraphic): bars or a line
// over a frame of width x height, one value per label, labels under each.
QJsonArray chartLayers(const QStringList &labels, const QVector<double> &values, bool line, int width, int height);

}

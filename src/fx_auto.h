#pragma once
#include <QSizeF>
#include <QString>
#include <QVector>
struct StyleOp;
struct Effect;
struct EffectDef;
struct Layer;
namespace autofx {
void appendCatalog(QVector<EffectDef> &defs);
bool handles(const QString &type);
bool curves(const Effect &effect, double time, const Layer &layer, Effect *out);
bool paintBucket(const Effect &effect, double time, const Layer &layer, QSizeF size, StyleOp *out);
}

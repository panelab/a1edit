#pragma once
#include <QCoreApplication>
#include <QString>
#include <QVariantList>
namespace audiopresets {
QVariantList forType(const QString &type);
bool has(const QString &type);
}

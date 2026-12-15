#pragma once
#include "interchange.h"
#include "timelinestate.h"
#include <QByteArray>
#include <QString>
namespace avidexport {
QString ale(const TimelineState &state);
QByteArray aaf(const QString &title, const TimelineState &state);
interchange::Imported parseAaf(const QByteArray &bytes);
}

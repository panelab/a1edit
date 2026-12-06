#include "datatemplate.h"
#include "effects.h"

#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace datatemplate {

namespace {
const int kMaxRows = 10000;
const int kMaxColumns = 200;

bool isColor(const QString &text)
{
    static const QRegularExpression hex("^#?[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$");
    return hex.match(text.trimmed()).hasMatch();
}

QString colorText(const QString &text)
{
    const QString t = text.trimmed();
    return t.startsWith('#') ? t : "#" + t;
}

bool toNumber(const QString &text, double *out)
{
    bool ok = false;
    const double v = text.trimmed().toDouble(&ok);
    if (ok && std::isfinite(v)) {
        *out = v;
        return true;
    }
    return false;
}

QString squash(const QString &text) { return text.simplified().remove(' ').toLower(); }
}

Table parse(const QString &text, bool tabs)
{
    Table table;
    QVector<QStringList> lines;
    QStringList row;
    QString cell;
    bool quoted = false, any = false;
    const QChar sep = tabs ? QChar('\t') : QChar(',');
    auto endCell = [&] { row.append(cell.trimmed()); cell.clear(); any = true; };
    auto endRow = [&] {
        if (any || !cell.isEmpty())
            endCell();
        // A blank line isn't a row.
        if (!(row.size() == 1 && row.first().isEmpty()) && !row.isEmpty())
            lines.append(row.mid(0, kMaxColumns));
        row.clear();
        any = false;
    };
    for (qsizetype i = 0; i < text.size() && lines.size() <= kMaxRows; ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    cell += '"';
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                cell += c;
            }
        } else if (c == '"' && cell.trimmed().isEmpty()) {
            cell.clear();
            quoted = true;
        } else if (c == sep) {
            endCell();
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
            endRow();
        } else {
            cell += c;
        }
    }
    endRow();
    if (lines.isEmpty()) {
        table.error = QObject::tr("The spreadsheet is empty.");
        return table;
    }
    table.columns = lines.takeFirst();
    for (int c = 0; c < table.columns.size(); ++c)
        if (table.columns[c].isEmpty())
            table.columns[c] = QObject::tr("Column %1").arg(c + 1);
    for (QStringList &r : lines) {
        while (r.size() < table.columns.size())
            r.append(QString());
        r = r.mid(0, table.columns.size());
    }
    table.rows = lines.mid(0, kMaxRows);
    for (int c = 0; c < table.columns.size(); ++c)
        table.types.append(columnType(table.rows, c));
    return table;
}

Table read(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        Table t;
        t.error = QObject::tr("Couldn't read %1.").arg(QFileInfo(path).fileName());
        return t;
    }
    // Spreadsheets this size are a few MB at most.
    QString text = QString::fromUtf8(file.read(32 * 1024 * 1024));
    if (text.startsWith(QChar(0xfeff)))
        text.remove(0, 1);
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool tabs = suffix == "tsv" || suffix == "tab" || text.left(text.indexOf('\n')).contains('\t');
    return parse(text, tabs);
}

QString columnType(const QVector<QStringList> &rows, int column)
{
    bool number = true, color = true, filled = false;
    for (const QStringList &r : rows) {
        const QString v = r.value(column).trimmed();
        if (v.isEmpty())
            continue;
        filled = true;
        double d;
        number = number && toNumber(v, &d);
        color = color && isColor(v) && !(v.size() == 6 && toNumber(v, &d)); // 123456 reads as a number
        if (!number && !color)
            break;
    }
    return !filled ? "text" : number ? "number" : color ? "color" : "text";
}

QVector<Field> fields(const Clip &clip)
{
    QVector<Field> out;
    QStringList used;
    auto unique = [&](QString name) {
        name = name.simplified().left(40);
        if (name.isEmpty())
            name = QObject::tr("Layer");
        QString candidate = name;
        for (int n = 2; used.contains(candidate, Qt::CaseInsensitive); ++n)
            candidate = name + " " + QString::number(n);
        used.append(candidate);
        return candidate;
    };
    for (int i = 0; i < clip.effects.size(); ++i) {
        const Effect &e = clip.effects[i];
        if (!effects::isLayer(e.type))
            continue;
        const QString own = e.strings.value("layerName").toString().trimmed();
        if (e.type == "text") {
            const QString base = unique(!own.isEmpty() ? own : e.strings.value("text").toString().section('\n', 0, 0));
            out.append({base, "text", i, "text", false});
            out.append({base + " " + QObject::tr("Color"), "color", i, "color", false});
            out.append({base + " " + QObject::tr("Size"), "number", i, "size", true});
        } else if (e.type == "shape") {
            const QString base = unique(!own.isEmpty() ? own : e.strings.value("shape", "Rectangle").toString());
            out.append({base + " " + QObject::tr("Color"), "color", i, "color", false});
            out.append({base + " " + QObject::tr("Width"), "number", i, "width", true});
            out.append({base + " " + QObject::tr("Height"), "number", i, "height", true});
        } else if (e.type == "image") {
            const QString base = unique(!own.isEmpty() ? own : QFileInfo(e.strings.value("path").toString()).completeBaseName());
            out.append({base, "media", i, "path", false});
        }
    }
    return out;
}

QVariant value(const Clip &clip, const Field &field)
{
    if (field.layer < 0 || field.layer >= clip.effects.size())
        return {};
    const Effect &e = clip.effects[field.layer];
    if (field.param)
        return e.param(field.key, 0);
    const EffectDef *def = effects::find(e.type);
    QString fallback;
    if (def)
        for (const StringDef &s : def->strings)
            if (s.key == field.key)
                fallback = s.defaultValue;
    return e.strings.value(field.key, fallback).toString();
}

bool apply(Clip &clip, const Field &field, const QString &text)
{
    if (field.layer < 0 || field.layer >= clip.effects.size())
        return false;
    Effect &e = clip.effects[field.layer];
    if (field.kind == "number") {
        double v;
        if (!toNumber(text, &v))
            return false;
        const EffectDef *def = effects::find(e.type);
        if (def)
            for (const ParamDef &p : def->params)
                if (p.key == field.key)
                    v = std::clamp(v, p.min, p.max);
        Param p = e.params.value(field.key, Param{v, {}});
        p.value = v;
        p.keys.clear(); // a value from the sheet holds still
        e.params.insert(field.key, p);
        return true;
    }
    if (field.kind == "color") {
        if (!isColor(text))
            return false;
        e.strings.insert(field.key, colorText(text));
        return true;
    }
    e.strings.insert(field.key, text.left(4000));
    if (field.kind == "text" && clip.kind == "title" && field.key == "text")
        clip.name = text.simplified().left(40);
    return true;
}

QHash<QString, int> resolve(const QVector<Field> &list, const Table &table, const QVariantMap &mapping)
{
    QHash<QString, int> out;
    for (const Field &f : list) {
        int column = -1;
        if (mapping.contains(f.name)) {
            column = table.columns.indexOf(mapping.value(f.name).toString());
        } else {
            for (int c = 0; c < table.columns.size() && column < 0; ++c)
                if (squash(table.columns[c]) == squash(f.name))
                    column = c;
        }
        if (column >= 0)
            out.insert(f.name, column);
    }
    return out;
}

QJsonArray chartLayers(const QStringList &labels, const QVector<double> &values, bool line, int width, int height)
{
    QJsonArray layers;
    const int n = int(values.size());
    if (n == 0)
        return layers;
    double top = 0, bottom = 0;
    for (double v : values) {
        top = std::max(top, v);
        bottom = std::min(bottom, v);
    }
    if (top - bottom <= 0)
        top = bottom + 1;
    // The plot: 70% of the frame wide, 50% tall, its baseline a little
    // below the middle; labels under it.
    const double plotW = width * 0.7, plotH = height * 0.5;
    const double left = -plotW / 2, base = height * 0.18; // y offsets from the frame's center, down positive
    const double zero = base - plotH * (0 - bottom) / (top - bottom);
    const double slot = plotW / n;
    auto yOf = [&](double v) { return base - plotH * (v - bottom) / (top - bottom); };
    if (line) {
        Effect path = effects::make("shape");
        path.strings["shape"] = "Path";
        path.strings["layerName"] = QObject::tr("Line");
        path.params["width"].value = plotW;
        path.params["height"].value = plotH;
        path.params["x"].value = 0;
        path.params["y"].value = base - plotH / 2;
        path.params["fillOn"].value = 0;
        path.params["strokeOn"].value = 1;
        path.params["outline"].value = std::max(2.0, height / 160.0);
        path.params["strokePosition"].value = 1;
        path.params["pathOpen"].value = 1;
        path.strings["outlineColor"] = "#2d8ceb";
        QStringList points;
        for (int i = 0; i < n; ++i) {
            const double x = (left + slot * (i + 0.5)) / plotW;          // -0.5..0.5 in the box
            const double y = (yOf(values[i]) - (base - plotH / 2)) / plotH;
            points << QString("%1,%2").arg(x, 0, 'f', 4).arg(y, 0, 'f', 4);
        }
        path.strings["path"] = points.join(';');
        layers.append(effectToJson(path));
    } else {
        for (int i = 0; i < n; ++i) {
            Effect bar = effects::make("shape");
            bar.strings["layerName"] = labels.value(i, QString::number(i + 1));
            const double h = std::max(1.0, std::abs(yOf(values[i]) - zero));
            bar.params["width"].value = slot * 0.7;
            bar.params["height"].value = h;
            bar.params["x"].value = left + slot * (i + 0.5);
            bar.params["y"].value = std::min(yOf(values[i]), zero) + h / 2;
            bar.strings["color"] = "#2d8ceb";
            layers.append(effectToJson(bar));
        }
    }
    for (int i = 0; i < n; ++i) {
        Effect label = effects::make("text");
        label.strings["text"] = labels.value(i);
        label.strings["layerName"] = QObject::tr("Label %1").arg(i + 1);
        label.params["size"].value = std::clamp(slot * 0.25, 12.0, height / 22.0);
        label.params["x"].value = left + slot * (i + 0.5);
        label.params["y"].value = base + height * 0.05;
        layers.append(effectToJson(label));
    }
    return layers;
}

}

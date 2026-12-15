#pragma once
#include <QMap>
#include <QHash>
#include <QString>
#include <QStringList>
#include <memory>
namespace imageseq {
struct Run {
    QString pattern;
    QMap<int, QString> files;
    int first = 0;
    int last = -1;
    int frames() const { return files.isEmpty() ? 0 : last - first + 1; }
    QString fileFor(qint64 index) const;
};
bool isPattern(const QString &path);
QString patternFor(const QString &file);
bool matches(const QString &pattern, const QString &fileName);
std::shared_ptr<const Run> scan(const QString &pattern);
QStringList group(const QStringList &files);
QHash<QString, QString> patternsFor(const QStringList &files);
void rememberRate(const QString &pattern, int num, int den);
double rate(const QString &pattern, double fallback);
}

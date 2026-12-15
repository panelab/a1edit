#pragma once
#include <QString>
#include <QVector>
namespace remix {
struct Jump {
    double from = -1;
    double to = -1;
    double score = 0;
    bool valid() const { return from >= 0; }
};
Jump find(const QString &path, double in, double duration, double target);
struct Options {
    int segments = 1;
    int variation = 0;
};
QVector<Jump> plan(const QString &path, double in, double duration, double target, const Options &options, int *variations = nullptr);
}

#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>
namespace captionexport {
constexpr int kDefaultStyle = 1000000;
struct CueStyle {
    int id = 0;
    QString font;
    double size = 0;
    bool bold = false;
    bool italic = false;
    QString color = "#ffffff";
    QString background = "#000000";
    double backgroundOpacity = 0;
    QString align = "Center";
    bool top = false;
    QString emphasisColor;
};
struct Cue {
    double start = 0;
    double end = 0;
    QString text;
    CueStyle style;
    QVector<int> emphasis;
};
QStringList formats();
QString extension(const QString &format);
QByteArray write(const QString &format, const QVector<Cue> &cues, double fps, bool dropFrame, const QString &title = {});
QByteArray sccBytes(const QString &text);
quint8 parity(quint8 byte);
QStringList wrap608(const QString &text);
}

#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>
namespace psd {
struct Layer {
    QString name;
    QRect rect;
    int opacity = 255;
    bool visible = true;
    QByteArray blendMode;
    QString folder;
    QImage image;
};
struct Document {
    bool valid = false;
    QString error;
    QSize size;
    int depth = 8;
    QVector<Layer> layers;
    QImage composite;
};
Document read(const QString &path, bool pixels = true);
Document parse(const QByteArray &data, bool pixels = true);
QImage onCanvas(const Document &doc, int layer);
QImage merge(const Document &doc, const QList<int> &layers);
int layerCount(const QString &path);
bool writeBlank(const QString &path, QSize size, const QString &layer, QString *error = nullptr);
}

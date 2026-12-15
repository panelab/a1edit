#pragma once
#include "onnxrt.h"
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <memory>
#include <vector>
namespace aiseg {
struct Embedding {
    onnx::Tensor tensor;
    QSize picture;
};
std::shared_ptr<const Embedding> embed(const QImage &picture, QString *error = nullptr);
struct Point {
    QPointF at;
    bool include = true;
};
struct Prompt {
    QVector<Point> points;
    QRectF box;
    std::vector<float> previous;
};
struct Selection {
    QImage mask;
    std::vector<float> lowRes;
    double score = 0;
    int area = 0;
};
Selection select(const Embedding &embedding, const Prompt &prompt, QSize size, QString *error = nullptr);
bool maskPrompt(const QImage &mask, QPointF *point, QRectF *box);
QImage subject(const QImage &picture, QString *error = nullptr);
QImage portrait(const QImage &picture, QString *error = nullptr);
class VideoMatting {
public:
    QImage next(const QImage &picture, double downsample, QString *error = nullptr);
    void reset();
private:
    onnx::Tensor m_state[4];
    QSize m_size;
};
double videoDownsample(QSize picture);
}

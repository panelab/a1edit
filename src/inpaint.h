#pragma once
#include <QImage>
#include <functional>
namespace inpaint {
QImage fill(const QImage &picture, const QImage &mask, const std::function<bool(double)> &progress = {});
}

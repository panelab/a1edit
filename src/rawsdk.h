#pragma once
#include <QImage>
#include <QString>
#include <memory>
namespace rawsdk {
enum Vendor { None, Braw, R3d };
Vendor vendorFor(const QString &path);
QString vendorName(Vendor vendor);
bool built(Vendor vendor);
void setLibraryPath(Vendor vendor, const QString &folder);
QString libraryPath(Vendor vendor);
bool load(Vendor vendor, QString *error = nullptr);
QString status(Vendor vendor);
struct ClipInfo {
    int width = 0, height = 0;
    double fps = 0;
    qint64 frames = 0;
    QString camera;
};
class Clip {
public:
    virtual ~Clip() = default; virtual ClipInfo info() const = 0; virtual QImage frame(qint64 index, QSize maxSize = {}) = 0;
};
std::unique_ptr<Clip> open(const QString &path, QString *error = nullptr);
int scaleFor(QSize full, QSize maxSize);
}

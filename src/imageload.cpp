#include "imageload.h"

#include "mediainfo.h"
#include "videodecoder.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QTemporaryFile>
#include <QTransform>

#ifdef A1EDIT_SVG
#include <QSvgRenderer>
#endif

#include <algorithm>
#include <cmath>

namespace imageload {

namespace {

constexpr int kDefaultSvgSize = 1024;
constexpr int kMaxRasterSide = 8192;

QSize normalizeSvgSize(const QSizeF &raw)
{
    double w = raw.width();
    double h = raw.height();
    if (!(w > 0.0) || !(h > 0.0) || !std::isfinite(w) || !std::isfinite(h))
        return QSize(kDefaultSvgSize, kDefaultSvgSize);
    const double longest = std::max(w, h);
    if (longest > kMaxRasterSide) {
        const double scale = kMaxRasterSide / longest;
        w *= scale;
        h *= scale;
    }
    return QSize(std::max(1, int(std::lround(w))), std::max(1, int(std::lround(h))));
}

bool isSvgSuffix(const QString &suffix)
{
    return suffix == QLatin1String("svg") || suffix == QLatin1String("svgz");
}

bool probeSvg(const QString &path, MediaInfo *out)
{
    QSize sz;
#ifdef A1EDIT_SVG
    QSvgRenderer renderer(path);
    if (!renderer.isValid())
        return false;
    QSizeF raw = renderer.defaultSize();
    if (raw.isEmpty())
        raw = renderer.viewBoxF().size();
    sz = normalizeSvgSize(raw);
#else
    QImageReader reader(path);
    if (!reader.canRead())
        return false;
    sz = normalizeSvgSize(QSizeF(reader.size()));
#endif
    if (sz.width() <= 0 || sz.height() <= 0)
        return false;
    out->hasVideo = true;
    out->isStill = true;
    out->hasAudio = false;
    out->durationUs = -1;
    out->codedWidth = sz.width();
    out->width = sz.width();
    out->height = sz.height();
    out->rotation = 0;
    out->bitDepth = 8;
    out->hasAlpha = true;
    out->videoCodec = QStringLiteral("svg");
    return true;
}

QImage renderSvgFile(const QString &path, QSize *origSize)
{
#ifdef A1EDIT_SVG
    QSvgRenderer renderer(path);
    if (!renderer.isValid())
        return {};
    QSizeF raw = renderer.defaultSize();
    if (raw.isEmpty())
        raw = renderer.viewBoxF().size();
    const QSize sz = normalizeSvgSize(raw);
    QImage premul(sz, QImage::Format_ARGB32_Premultiplied);
    if (premul.isNull())
        return {};
    premul.fill(Qt::transparent);
    QPainter painter(&premul);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(sz)));
    painter.end();
    if (origSize)
        *origSize = sz;
    return premul.convertToFormat(QImage::Format_RGBA8888);
#else
    QImageReader reader(path);
    if (!reader.canRead())
        return {};
    const QSize sz = normalizeSvgSize(QSizeF(reader.size()));
    reader.setScaledSize(sz);
    QImage img = reader.read();
    if (img.isNull())
        return {};
    if (origSize)
        *origSize = img.size();
    return img.convertToFormat(QImage::Format_RGBA8888);
#endif
}

QImage renderSvgBytes(const QByteArray &data, QSize *origSize)
{
#ifdef A1EDIT_SVG
    QSvgRenderer renderer(data);
    if (!renderer.isValid())
        return {};
    QSizeF raw = renderer.defaultSize();
    if (raw.isEmpty())
        raw = renderer.viewBoxF().size();
    const QSize sz = normalizeSvgSize(raw);
    QImage premul(sz, QImage::Format_ARGB32_Premultiplied);
    if (premul.isNull())
        return {};
    premul.fill(Qt::transparent);
    QPainter painter(&premul);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(sz)));
    painter.end();
    if (origSize)
        *origSize = sz;
    return premul.convertToFormat(QImage::Format_RGBA8888);
#else
    QBuffer buf;
    buf.setData(data);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf, "svg");
    if (!reader.canRead())
        return {};
    const QSize sz = normalizeSvgSize(QSizeF(reader.size()));
    reader.setScaledSize(sz);
    QImage img = reader.read();
    if (img.isNull())
        return {};
    if (origSize)
        *origSize = img.size();
    return img.convertToFormat(QImage::Format_RGBA8888);
#endif
}

QImage loadViaQt(const QString &path, QSize *origSize)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    if (!reader.canRead())
        return {};
    QImage img = reader.read();
    if (img.isNull())
        return {};
    if (origSize)
        *origSize = img.size();
    return img.format() == QImage::Format_RGBA8888 ? img : img.convertToFormat(QImage::Format_RGBA8888);
}

} // namespace

bool isAnimatedWebpBytes(const QByteArray &data)
{
    if (data.size() < 12)
        return false;
    if (data[0] != 'R' || data[1] != 'I' || data[2] != 'F' || data[3] != 'F'
        || data[8] != 'W' || data[9] != 'E' || data[10] != 'B' || data[11] != 'P')
        return false;
    qsizetype pos = 12;
    while (pos + 8 <= data.size()) {
        const QByteArrayView tag(data.constData() + pos, 4);
        const quint32 chunkSize = quint32(uchar(data[pos + 4]))
                                  | (quint32(uchar(data[pos + 5])) << 8)
                                  | (quint32(uchar(data[pos + 6])) << 16)
                                  | (quint32(uchar(data[pos + 7])) << 24);
        if (tag == "ANIM")
            return true;
        if (tag == "VP8X" && chunkSize >= 10 && pos + 9 <= data.size()) {
            const uchar flags = uchar(data[pos + 8]);
            if (flags & 0x02)
                return true;
        }
        const qsizetype padded = qsizetype(chunkSize) + (chunkSize & 1u);
        if (padded < 0 || pos + 8 + padded <= pos)
            break;
        pos += 8 + padded;
    }
    return false;
}

bool isAnimatedWebp(const QString &path)
{
    if (QFileInfo(path).suffix().compare(QLatin1String("webp"), Qt::CaseInsensitive) != 0)
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return isAnimatedWebpBytes(file.read(4096));
}

bool preferNative(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (isSvgSuffix(suffix))
        return true;
    if (suffix == QLatin1String("webp") && isAnimatedWebp(path))
        return true;
#ifdef Q_OS_MACOS
    // On macOS, ImageIO preserves auxiliary alpha in HEIC/HEIF/AVIF and
    // decodes ICNS/JXL reliably, while FFmpeg stays first for PNG/JPEG/BMP/
    // 16-bit TIFF/EXR/DPX/TGA/layered PSD/animated GIF.
    if (suffix == QLatin1String("heic") || suffix == QLatin1String("heif")
        || suffix == QLatin1String("avif") || suffix == QLatin1String("icns")
        || suffix == QLatin1String("jxl"))
        return true;
#endif
    return false;
}

bool probeNative(const QString &path, MediaInfo *out)
{
    if (!out || path.isEmpty())
        return false;
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (isSvgSuffix(suffix))
        return probeSvg(path, out);
#ifdef Q_OS_MACOS
    if (probeMacImage(path, out))
        return true;
#endif
    QImageReader reader(path);
    if (!reader.canRead())
        return false;
    // Never steal animated GIF from FFmpeg.
    if (suffix == QLatin1String("gif") && reader.supportsAnimation() && reader.imageCount() != 1)
        return false;
    QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0)
        return false;
    if (reader.transformation() & QImageIOHandler::TransformationRotate90)
        size.transpose();
    const QImage::Format fmt = reader.imageFormat();
    const bool hasAlpha = fmt == QImage::Format_ARGB32 || fmt == QImage::Format_ARGB32_Premultiplied
                          || fmt == QImage::Format_RGBA8888 || fmt == QImage::Format_RGBA8888_Premultiplied
                          || fmt == QImage::Format_RGBA64 || fmt == QImage::Format_RGBA64_Premultiplied
                          || suffix == QLatin1String("ico") || suffix == QLatin1String("icns");
    out->hasVideo = true;
    out->isStill = true;
    out->hasAudio = false;
    out->durationUs = -1;
    out->codedWidth = size.width();
    out->width = size.width();
    out->height = size.height();
    out->rotation = 0;
    out->bitDepth = 8;
    out->hasAlpha = hasAlpha;
    out->videoCodec = suffix.isEmpty() ? QStringLiteral("image") : suffix;
    return true;
}

QImage loadNative(const QString &path, QSize *origSize)
{
    if (path.isEmpty())
        return {};
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (isSvgSuffix(suffix))
        return renderSvgFile(path, origSize);
#ifdef Q_OS_MACOS
    if (QImage macImg = loadMacImage(path, origSize); !macImg.isNull())
        return macImg;
#endif
    return loadViaQt(path, origSize);
}

QImage loadNativeFromData(const QByteArray &data, const QString &formatHint)
{
    if (data.isEmpty())
        return {};
    const QString hint = formatHint.toLower();
    if (hint == QLatin1String("svg") || hint == QLatin1String("svg+xml")
        || (hint.isEmpty() && data.left(512).toLower().contains("<svg"))) {
        if (QImage svg = renderSvgBytes(data, nullptr); !svg.isNull())
            return svg;
    }
#ifdef Q_OS_MACOS
    if (QImage macImg = loadMacImageFromData(data, nullptr); !macImg.isNull())
        return macImg;
#endif
    {
        QBuffer buf;
        buf.setData(data);
        buf.open(QIODevice::ReadOnly);
        QImageReader reader(&buf, hint.isEmpty() ? QByteArray() : hint.toLatin1());
        reader.setAutoTransform(true);
        if (reader.canRead()) {
            QImage img = reader.read();
            if (!img.isNull())
                return img.format() == QImage::Format_RGBA8888 ? img : img.convertToFormat(QImage::Format_RGBA8888);
        }
    }
    // Fallback for formats Qt's imageformat plugins lack (e.g. TIFF/WebP/HEIC
    // on Linux): decode through FFmpeg via a scoped temporary file.
    const QString ext = hint.isEmpty() ? QStringLiteral("img") : hint;
    QTemporaryFile tmp(QStringLiteral("a1edit_clip_XXXXXX.") + ext);
    if (tmp.open()) {
        if (tmp.write(data) == data.size() && tmp.flush()) {
            const QString tmpPath = tmp.fileName();
            tmp.close();
            VideoDecoder decoder(tmpPath, false);
            if (decoder.isOpen()) {
                QImage decoded = decoder.frameAt(0);
                if (!decoded.isNull())
                    return decoded.convertToFormat(QImage::Format_RGBA8888);
            }
        }
    }
    return {};
}

QImage loadAny(const QString &path)
{
    if (path.isEmpty())
        return {};
    if (preferNative(path)) {
        if (QImage native = loadNative(path); !native.isNull())
            return native;
    }
    {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        if (reader.canRead()) {
            QImage img = reader.read();
            if (!img.isNull())
                return img;
        }
    }
#ifdef Q_OS_MACOS
    if (QImage macImg = loadMacImage(path); !macImg.isNull())
        return macImg;
#endif
    VideoDecoder decoder(path, false);
    if (decoder.isOpen())
        return decoder.frameAt(0);
    return {};
}

QSize probeSize(const QString &path)
{
    if (path.isEmpty())
        return {};
    if (preferNative(path)) {
        MediaInfo info;
        if (probeNative(path, &info) && info.width > 0 && info.height > 0)
            return QSize(info.width, info.height);
    }
    {
        QImageReader reader(path);
        if (reader.canRead()) {
            QSize size = reader.size();
            if (size.isValid() && size.width() > 0 && size.height() > 0) {
                if (reader.transformation() & QImageIOHandler::TransformationRotate90)
                    size.transpose();
                return size;
            }
        }
    }
#ifdef Q_OS_MACOS
    {
        MediaInfo info;
        if (probeMacImage(path, &info) && info.width > 0 && info.height > 0)
            return QSize(info.width, info.height);
    }
#endif
    const MediaInfo info = MediaInfo::probe(path);
    return (info.valid && info.hasVideo && info.width > 0 && info.height > 0) ? QSize(info.width, info.height) : QSize();
}

#ifndef Q_OS_MACOS
qint64 osClipboardChangeCount()
{
    return -1;
}
#endif

} // namespace imageload

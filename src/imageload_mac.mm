#include "imageload.h"

#include "mediainfo.h"

#include <QFileInfo>
#include <QScopeGuard>
#include <QTransform>

#import <AppKit/AppKit.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>

namespace imageload {

namespace {

int readIntProperty(CFDictionaryRef dict, CFStringRef key, int fallback = 0)
{
    if (!dict)
        return fallback;
    CFTypeRef val = CFDictionaryGetValue(dict, key);
    if (!val || CFGetTypeID(val) != CFNumberGetTypeID())
        return fallback;
    int result = fallback;
    if (CFNumberGetValue(static_cast<CFNumberRef>(val), kCFNumberIntType, &result))
        return result;
    return fallback;
}

bool readBoolProperty(CFDictionaryRef dict, CFStringRef key, bool fallback = false)
{
    if (!dict)
        return fallback;
    CFTypeRef val = CFDictionaryGetValue(dict, key);
    if (!val)
        return fallback;
    if (CFGetTypeID(val) == CFBooleanGetTypeID())
        return CFBooleanGetValue(static_cast<CFBooleanRef>(val));
    if (CFGetTypeID(val) == CFNumberGetTypeID()) {
        int v = 0;
        if (CFNumberGetValue(static_cast<CFNumberRef>(val), kCFNumberIntType, &v))
            return v != 0;
    }
    return fallback;
}

QImage applyExifOrientation(QImage img, int orientation)
{
    switch (orientation) {
    case 2:
        return img.transformed(QTransform::fromScale(-1.0, 1.0));
    case 3:
        return img.transformed(QTransform().rotate(180.0));
    case 4:
        return img.transformed(QTransform::fromScale(1.0, -1.0));
    case 5:
        return img.transformed(QTransform().rotate(90.0) * QTransform::fromScale(-1.0, 1.0));
    case 6:
        return img.transformed(QTransform().rotate(90.0));
    case 7:
        return img.transformed(QTransform().rotate(90.0) * QTransform::fromScale(1.0, -1.0));
    case 8:
        return img.transformed(QTransform().rotate(270.0));
    default:
        return img;
    }
}

QImage decodeImageSource(CGImageSourceRef src, QSize *origSize)
{
    if (!src || CGImageSourceGetCount(src) < 1)
        return {};

    int orientation = 1;
    if (CFDictionaryRef props = CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr)) {
        auto releaseProps = qScopeGuard([&] { CFRelease(props); });
        orientation = readIntProperty(props, kCGImagePropertyOrientation, 1);
    }

    CGImageRef cgImage = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    if (!cgImage)
        return {};
    auto releaseCgImage = qScopeGuard([&] { CGImageRelease(cgImage); });

    const int rawW = int(CGImageGetWidth(cgImage));
    const int rawH = int(CGImageGetHeight(cgImage));
    if (rawW <= 0 || rawH <= 0)
        return {};

    QImage premul(rawW, rawH, QImage::Format_RGBA8888_Premultiplied);
    if (premul.isNull())
        return {};
    premul.fill(Qt::transparent);

    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!srgb)
        return {};
    auto releaseColorSpace = qScopeGuard([&] { CGColorSpaceRelease(srgb); });

    const CGBitmapInfo bitmapInfo = static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Big)
                                    | static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast);
    CGContextRef ctx = CGBitmapContextCreate(premul.bits(), size_t(rawW), size_t(rawH), 8,
                                             size_t(premul.bytesPerLine()), srgb, bitmapInfo);
    if (!ctx)
        return {};
    auto releaseCtx = qScopeGuard([&] { CGContextRelease(ctx); });

    CGContextDrawImage(ctx, CGRectMake(0, 0, CGFloat(rawW), CGFloat(rawH)), cgImage);

    // Convert premultiplied RGBA8888 from CoreGraphics into straight RGBA8888,
    // then apply EXIF orientation so the output is always upright.
    QImage straight = premul.convertToFormat(QImage::Format_RGBA8888);
    if (orientation >= 2 && orientation <= 8)
        straight = applyExifOrientation(std::move(straight), orientation);
    if (origSize)
        *origSize = straight.size();
    return straight;
}

} // namespace

bool probeMacImage(const QString &path, MediaInfo *out)
{
    if (!out || path.isEmpty())
        return false;
    const QByteArray utf8 = path.toUtf8();
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(utf8.constData()), utf8.size(), false);
    if (!url)
        return false;
    auto releaseUrl = qScopeGuard([&] { CFRelease(url); });

    CGImageSourceRef src = CGImageSourceCreateWithURL(url, nullptr);
    if (!src)
        return false;
    auto releaseSrc = qScopeGuard([&] { CFRelease(src); });

    if (CGImageSourceGetCount(src) < 1)
        return false;

    CFDictionaryRef props = CGImageSourceCopyPropertiesAtIndex(src, 0, nullptr);
    if (!props)
        return false;
    auto releaseProps = qScopeGuard([&] { CFRelease(props); });

    int width = readIntProperty(props, kCGImagePropertyPixelWidth, 0);
    int height = readIntProperty(props, kCGImagePropertyPixelHeight, 0);
    if (width <= 0 || height <= 0)
        return false;

    const int orientation = readIntProperty(props, kCGImagePropertyOrientation, 1);
    if (orientation >= 5 && orientation <= 8)
        std::swap(width, height);

    const bool hasAlpha = readBoolProperty(props, kCGImagePropertyHasAlpha, false);
    const int depth = readIntProperty(props, kCGImagePropertyDepth, 8);
    const QString suffix = QFileInfo(path).suffix().toLower();

    out->hasVideo = true;
    out->isStill = true;
    out->hasAudio = false;
    out->durationUs = -1;
    out->codedWidth = width;
    out->width = width;
    out->height = height;
    out->rotation = 0; // loadMacImage outputs upright pixels
    out->bitDepth = depth > 0 ? depth : 8;
    out->hasAlpha = hasAlpha;
    out->videoCodec = suffix.isEmpty() ? QStringLiteral("imageio") : suffix;
    return true;
}

QImage loadMacImage(const QString &path, QSize *origSize)
{
    if (path.isEmpty())
        return {};
    const QByteArray utf8 = path.toUtf8();
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(utf8.constData()), utf8.size(), false);
    if (!url)
        return {};
    auto releaseUrl = qScopeGuard([&] { CFRelease(url); });

    CGImageSourceRef src = CGImageSourceCreateWithURL(url, nullptr);
    if (!src)
        return {};
    auto releaseSrc = qScopeGuard([&] { CFRelease(src); });

    return decodeImageSource(src, origSize);
}

QImage loadMacImageFromData(const QByteArray &data, QSize *origSize)
{
    if (data.isEmpty())
        return {};
    CFDataRef cfData = CFDataCreate(kCFAllocatorDefault,
                                    reinterpret_cast<const UInt8 *>(data.constData()),
                                    CFIndex(data.size()));
    if (!cfData)
        return {};
    auto releaseData = qScopeGuard([&] { CFRelease(cfData); });

    CGImageSourceRef src = CGImageSourceCreateWithData(cfData, nullptr);
    if (!src)
        return {};
    auto releaseSrc = qScopeGuard([&] { CFRelease(src); });

    return decodeImageSource(src, origSize);
}

qint64 osClipboardChangeCount()
{
    @autoreleasepool {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        return pb ? qint64([pb changeCount]) : -1;
    }
}

} // namespace imageload

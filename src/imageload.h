#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

struct MediaInfo;

namespace imageload {

// True when a .webp file or byte stream uses animation (VP8X animation flag
// 0x02 or an ANIM chunk), which FFmpeg's single-frame webp decoder cannot read.
bool isAnimatedWebp(const QString &path);
bool isAnimatedWebpBytes(const QByteArray &data);

// True when this path should prefer native image loading before FFmpeg
// (SVG on all platforms, animated WebP, and ImageIO on macOS for HEIC/HEIF/
// AVIF/ICNS/JXL where FFmpeg drops auxiliary alpha or fails probing).
bool preferNative(const QString &path);

// Header-only probe for images handled natively (SVG via Qt6::Svg/QImageReader,
// macOS ImageIO CGImageSource for HEIC/HEIF/AVIF/ICNS/JXL/WebP/etc.).
// Populates MediaInfo video/size/alpha/codec fields; caller fills fps if unset.
bool probeNative(const QString &path, MediaInfo *out);

// Decode a still image natively into upright straight QImage::Format_RGBA8888.
// Does NOT call VideoDecoder (safe to call from VideoDecoder).
QImage loadNative(const QString &path, QSize *origSize = nullptr);

// Decode raw image bytes (e.g. from clipboard MIME payloads) into upright
// straight QImage::Format_RGBA8888.
QImage loadNativeFromData(const QByteArray &data, const QString &formatHint = {});

// Load any still image file: tries native loader / QImageReader first, then
// falls back to VideoDecoder(path, false).frameAt(0) (non-recursive).
QImage loadAny(const QString &path);

// Probe upright image dimensions from header without full decode when possible.
QSize probeSize(const QString &path);

// macOS [NSPasteboard generalPasteboard].changeCount (-1 on other platforms).
qint64 osClipboardChangeCount();

#ifdef Q_OS_MACOS
// Platform helpers implemented in imageload_mac.mm (ImageIO + AppKit).
bool probeMacImage(const QString &path, MediaInfo *out);
QImage loadMacImage(const QString &path, QSize *origSize = nullptr);
QImage loadMacImageFromData(const QByteArray &data, QSize *origSize = nullptr);
#endif

} // namespace imageload

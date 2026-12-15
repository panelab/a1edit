#pragma once
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <QJsonObject>
#include <QStringList>
class QProcess;
#include <QSet>
#include <QString>
namespace ff {
QString errorString(int code);
void quietLogs();
int displayRotation(const AVStream *stream);
int exifRotation(const QString &path);
AVBufferRef *sharedHardwareDevice(AVHWDeviceType type);
void hardwareDecodeResult(AVHWDeviceType type, bool ok);
void endHardwareGuard();
bool hardwareCanDecode(AVHWDeviceType type, AVCodecID codec, AVPixelFormat format);
QList<AVHWDeviceType> preferredHardware();
void setProresHardware(bool on);
bool cliHasEncoder(const QString &encoder);
void warmCapabilities();
void lowerPriority(QProcess *process);
QStringList backgroundThreads();
QSet<QString> cliEncoders();
QString cliStamp();
QByteArray vaapiDevice();
QStringList hwaccelArguments();
QJsonObject readProbeCache(const QString &name, const QString &key);
void writeProbeCache(const QString &name, const QString &key, QJsonObject values);
bool proresHardwareActive();
QStringList proresArguments(const QString &profile, const QString &pixelFormat, bool allowHardware = true);
}

#pragma once
#include <QSize>
#include <QString>
struct MediaInfo {
    QString path;
    QString name;
    bool valid = false;
    QString error;
    qint64 durationUs = 0;
    bool hasVideo = false;
    bool isStill = false;
    int width = 0;
    int height = 0;
    int fpsNum = 30;
    int fpsDen = 1;
    QString videoCodec;
    double keyframeGapSec = 0;
    QString startTimecode;
    bool hasAudio = false;
    int sampleRate = 0;
    int channels = 0;
    QString audioCodec;
    double fps() const { return fpsDen ? double(fpsNum) / fpsDen : 0; }
    QString summary() const;
    static MediaInfo probe(const QString &path);
    static void forgetProbes();
    static QSize knownDisplaySize(const QString &path);
    static QString knownFieldOrder(const QString &path);
    static void setInterpretedRate(const QString &path, int num, int den);
    static void setIndeterminateRate(int num, int den);
    static QString timecodeFromSamples(qint64 samples, int sampleRate, double fps);
    static double interpretation(const QString &path);
    static double knownFps(const QString &path);
    int nativeFpsNum = 0;
    int nativeFpsDen = 1;
    double pixelAspect = 1.0;
    double nativePixelAspect = 1.0;
    QString fieldOrder = "none";
    QString nativeFieldOrder = "none";
    int codedWidth = 0;
    static void setInterpretedAspect(const QString &path, double pixelAspect);
    static void setInterpretedFieldOrder(const QString &path, const QString &order);
    static void setInterpretedAlpha(const QString &path, const QString &mode);
    static QString interpretedAlpha(const QString &path);
private:
    static MediaInfo probeFile(const QString &path);
public:
    int bitDepth = 8;
    bool hasAlpha = false;
    QString hdr;
};

#pragma once
#include <QIODevice>
#include <QString>
#include <QVariantList>
#include <memory>
class AudioOut {
public:
    virtual ~AudioOut() = default; virtual bool start(QIODevice *feed) = 0; virtual void stop() = 0; virtual bool active() const = 0;
    virtual qint64 processedUSecs() const = 0; virtual double queuedSeconds() const = 0; virtual double latencySeconds() const = 0;
    int sampleRate() const { return m_rate; }
    int channels() const { return m_channels; }
    QString error() const { return m_error; }
    static std::unique_ptr<AudioOut> open(const QString &deviceClass, const QString &device, int rate, int channels, int bufferMs, QString *error);
    static QVariantList classes();
    static QVariantList devices(const QString &deviceClass);
protected:
    int m_rate = 48000;
    int m_channels = 2;
    QString m_error;
};

#pragma once
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <array>
#include <span>
#include <atomic>
#include <vector>
class QQuickImageProvider;
class AudioTap : public QObject {
    Q_OBJECT
    Q_PROPERTY(int track READ track WRITE setTrack NOTIFY trackChanged)
public:
    static AudioTap *instance();
    int track() const { return m_track.load(); }
    void setTrack(int track);
    void push(int track, const float *before, const float *after, int frames, const std::array<float, 4> &reduction, int rate = 48000);
    Q_INVOKABLE QVariantList spectrum(bool input, int bands = 96) const;
    Q_INVOKABLE QVariantList reduction() const;
    Q_INVOKABLE QVariantList levels(bool input) const;
    Q_INVOKABLE double correlation(bool input) const;
    Q_INVOKABLE double monoLoss(bool input) const;
    Q_INVOKABLE QVariantList goniometer(bool input, int count) const;
    Q_INVOKABLE QVariantMap loudness(const QString &key) const;
    Q_INVOKABLE void resetLoudness(const QString &key);
    Q_INVOKABLE QVariantList response(const QString &type, const QVariantMap &values, const QVariantList &hz) const;
    Q_INVOKABLE QVariantList transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb) const;
    Q_INVOKABLE QVariantList waveshape(const QString &type, const QVariantMap &values, const QVariantList &x) const;
    Q_INVOKABLE QVariantList decayCurve(const QString &type, const QVariantMap &values, double seconds, int points) const;
    Q_INVOKABLE QVariantList noiseProfileCurve(const QString &profile, int points) const;
    Q_INVOKABLE QVariantList presets(const QString &type) const;
    Q_INVOKABLE void setWatchMix(bool on);
    Q_INVOKABLE bool watchingMix() const { return m_watchMix.load(); }
    void pushMix(const float *stereo, int frames, int rate);
    Q_INVOKABLE QVariantList mixSpectrum(int bands = 96) const { return spectrumOf(2, bands); }
    Q_INVOKABLE QVariantList mixLevels() const { return levelsOf(2); }
    Q_INVOKABLE double mixCorrelation() const { return correlationOf(2); }
    Q_INVOKABLE double mixMonoLoss() const { return monoLossOf(2); }
    Q_INVOKABLE QVariantList mixGoniometer(int count) const { return goniometerOf(2, count); }
    Q_INVOKABLE QVariantList mixSpectrogramStep(int bands = 96);
    Q_INVOKABLE int spectrogramColumns() const { return m_gramColumns; }
    QImage spectrogramImage() const;
    static QQuickImageProvider *imageProvider();
signals:
    void trackChanged();
private:
    std::span<const float> kept(int which) const;
    QVariantList spectrumOf(int which, int bands) const;
    QVariantList levelsOf(int which) const;
    double correlationOf(int which) const;
    double monoLossOf(int which) const;
    QVariantList goniometerOf(int which, int count) const;
    std::atomic<bool> m_watchMix{false};
    std::atomic<int> m_mixRate{48000};
    std::vector<float> m_mix;
    size_t m_mixPos = 0, m_mixFill = 0;
    mutable std::vector<float> m_mixOrdered; quint64 m_tapSerial = 0, m_mixSerial = 0; mutable quint64 m_mixOrderedSerial = ~quint64(0);
    struct SpectrumCache {
        quint64 serial = 0;
        int bands = 0;
        QVariantList values;
    };
    mutable SpectrumCache m_spectra[3];
    QImage m_gram;
    int m_gramNext = 0, m_gramColumns = 0;
    std::atomic<int> m_rate{48000};
    explicit AudioTap(QObject *parent = nullptr) : QObject(parent) {}
    std::atomic<int> m_track{-1};
    mutable QMutex m_mutex;
    std::vector<float> m_before, m_after;
    std::array<float, 4> m_reduction{};
};

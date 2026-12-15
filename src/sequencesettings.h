#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
struct SequenceSettings {
    QString editingMode = "custom";
    double pixelAspect = 1;
    QString fieldOrder = "progressive";
    QString workingColorSpace = "rec709";
    bool autoToneMap = true;
    QString toneMapMethod = "neutral";
    int graphicsWhite = 0;
    QString awareEffects = "project";
    double effectiveGraphicsWhite(double projectWhite) const { return graphicsWhite > 0 ? graphicsWhite : projectWhite; }
    bool effectiveAwareEffects(bool project) const { return awareEffects == "on" ? true : awareEffects == "off" ? false : project; }
    int audioRate = 48000;
    bool audioSamples = false;
    QString previewFormat = "auto";
    int previewWidth = 0;
    int previewHeight = 0;
    bool maxBitDepth = false;
    bool maxRenderQuality = false;
    bool compositeLinear = false;
    QString audioMix = "stereo";
    QString panLaw = "balance";
    int audioChannels = 2;
    QString vrProjection = "none";
    QString vrLayout = "mono";
    double vrHorizontal = 360;
    double vrVertical = 180;
    double shutterAngle = 180;
    double shutterPhase = -90;
    int blurSamples = 16;
    int blurSampleLimit = 128;
    QString formatTemplate;
    QString colorFromClip;
    QJsonObject toJson() const;
    static SequenceSettings fromJson(const QJsonObject &json);
    QVariantMap toMap() const;
    static SequenceSettings fromMap(const QVariantMap &map);
    static SequenceSettings fromMap(const QVariantMap &map, const SequenceSettings &base);
    bool operator==(const SequenceSettings &) const = default;
};
class SequencePresets : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList families READ families CONSTANT)
    Q_PROPERTY(QVariantList custom READ custom NOTIFY customChanged)
public:
    explicit SequencePresets(QObject *parent = nullptr);
    static QVariantList families();
    QVariantList custom() const;
    Q_INVOKABLE bool save(const QVariantMap &preset);
    Q_INVOKABLE bool remove(const QString &name);
    Q_INVOKABLE int importFile(const QString &path);
    static QString folder();
signals:
    void customChanged();
private:
    mutable QVariantList m_custom; mutable qint64 m_customStamp = -1; mutable bool m_customValid = false;
};

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// New Sequence > Settings beyond frame size and timebase: what the sequence
// is meant to be (Premiere's Editing Mode), its pixels and fields, the
// sound it exports at, what previews render as, and VR. Exports start from
// these; previews render with them.
struct SequenceSettings {
    QString editingMode = "custom";
    double pixelAspect = 1;             // a pixel's width over its height
    QString fieldOrder = "progressive"; // progressive, upper, lower
    QString workingColorSpace = "rec709";
    // Auto Tone Map Media: HDR clips fit into SDR (by toneMapMethod: clip,
    // neutral or filmic); off, they're cut at white.
    bool autoToneMap = true;
    bool outputGamutCompression = false; // HDR composite to SDR display or export
    QString toneMapMethod = "neutral";
    bool inverseGraphics = false;
    bool toneMappedOutput = false; // Wide gamut working space, Rec. 709 delivery.
    QString outputToneMapMethod = "inherit"; // Older projects follow media tone mapping.
    QString outputColorSpace() const { return toneMappedOutput ? QStringLiteral("rec709") : workingColorSpace; }
    QString outputCurve() const
    {
        if (outputToneMapMethod != "inherit")
            return outputToneMapMethod;
        return autoToneMap ? toneMapMethod : QStringLiteral("clip");
    }
    // Graphics White Override: the nits SDR white (titles, graphics) stands
    // for in this sequence's HDR output; 0 is the project's HDR Graphics White.
    int graphicsWhite = 0;
    // Color Space Aware Effects for this sequence: "project" (Same as
    // Project), "on" or "off".
    QString awareEffects = "project";
    // What applies: this sequence's override, else the project's value.
    double effectiveGraphicsWhite(double projectWhite) const { return graphicsWhite > 0 ? graphicsWhite : projectWhite; }
    bool effectiveAwareEffects(bool project) const { return awareEffects == "on" ? true : awareEffects == "off" ? false : project; }
    int audioRate = 48000;              // what exports default to
    bool audioSamples = false;          // show audio time in samples rather than frames
    QString previewFormat = "auto";     // auto, prores, dnxhr, h264
    int previewWidth = 0;               // 0 renders previews at the frame size
    int previewHeight = 0;
    bool maxBitDepth = false;
    bool maxRenderQuality = false;
    bool compositeLinear = false;       // Composite in Linear Color
    QString audioMix = "stereo";        // stereo, mono, 5.1, multichannel
    // Pan law: how loud a centred pan is against a hard one. "balance" (the
    // default) turns the far side down only; "-3", "-4.5" and "-6" dB keep
    // the power, split the difference, or keep the sum (linear).
    QString panLaw = "balance";
    int audioChannels = 2;
    // The mix's channel layout, as Request Layout picks it: "" by the mix
    // (mono, stereo, 5.1, or numbered), "quad", "7.1", "ambix1" (first
    // order Ambisonics, ACN order W Y Z X) or "custom" with its own labels.
    QString channelLayout;
    QStringList channelLabels;          // "custom": one short label per channel
    // Each channel's short name (L, R, C, LFE, ...), audioChannels of them.
    QStringList channelNames() const;
    static QStringList layoutNames(const QString &layout, int channels);
    QString vrProjection = "none";      // none, equirectangular
    QString vrLayout = "mono";          // mono, overUnder, sideBySide
    double vrHorizontal = 360;          // captured view, degrees
    double vrVertical = 180;
    // Motion blur, as an After Effects comp sets it: how long the shutter
    // stays open (degrees of a frame), where it opens relative to the frame
    // (degrees, -90 centers a 180 degree shutter on it), the fewest
    // samples a moving layer gets and the most adaptive sampling may use.
    double shutterAngle = 180;
    double shutterPhase = -90;
    int blurSamples = 16;
    int blurSampleLimit = 128;
    // The format template the sequence was set up with (formattemplates.h),
    // "" for none: the Export dialog starts from its preset.
    QString formatTemplate;
    // Set when the first clip's HDR (an iPhone's HLG, say) chose the
    // working color space: the clip's name, until the setup is confirmed
    // or changed. Color Management shows a warning while it is set.
    QString colorFromClip;

    QJsonObject toJson() const;
    static SequenceSettings fromJson(const QJsonObject &json);
    QVariantMap toMap() const;
    static SequenceSettings fromMap(const QVariantMap &map);
    static SequenceSettings fromMap(const QVariantMap &map, const SequenceSettings &base);
    bool operator==(const SequenceSettings &) const = default;
};

// Premiere's sequence presets (the families in New Sequence > Sequence
// Presets) and the user's own, kept as JSON files.
class SequencePresets : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList families READ families CONSTANT)
    Q_PROPERTY(QVariantList custom READ custom NOTIFY customChanged)

public:
    explicit SequencePresets(QObject *parent = nullptr);

    // [{name, presets: [{name, description, width, height, fpsNum, fpsDen,
    //   pixelAspect, fieldOrder, editingMode, audioRate, ...}]}]
    static QVariantList families();
    QVariantList custom() const;
    Q_INVOKABLE bool save(const QVariantMap &preset);
    Q_INVOKABLE bool remove(const QString &name);
    // A preset file of ours, or Premiere's .sqpreset; returns how many it added.
    Q_INVOKABLE int importFile(const QString &path);
    static QString folder();

signals:
    void customChanged();

private:
    mutable QVariantList m_custom;
    mutable qint64 m_customStamp = -1;
    mutable bool m_customValid = false;
};

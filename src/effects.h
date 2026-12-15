#pragma once
#include <QPointF>
#include <QColor>
#include <QJsonArray>
#include <QMap>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
struct Keyframe {
    double time = 0;
    double value = 0;
    int interpolation = 0;
    double inSpeed = 0;
    double inInfluence = 0;
    double outSpeed = 0;
    double outInfluence = 0;
    int spatial = 0;
    double spatialIn = 0;
    double spatialOut = 0;
    bool rove = false;
    bool operator==(const Keyframe &) const = default;
};
struct Param {
    double value = 0;
    QVector<Keyframe> keys;
    double at(double time) const;
    double velocityAt(double time) const;
    double atWithVelocity(double time, double *velocity) const;
    void sampleSpan(const double *times, int count, double *outValues, double *outVelocities) const;
    bool animated() const { return !keys.isEmpty(); }
    void setKey(double time, double value, int interpolation = -1);
    bool moveKey(double from, double to, double value);
    bool setInterpolation(double time, int interpolation);
    bool setSpatial(double time, int spatial);
    bool setRove(double time, bool rove);
    bool setSpatialHandles(double time, double in, double out);
    double autoSpatialOut(int index) const;
    bool setHandles(double time, double inSpeed, double inInfluence, double outSpeed, double outInfluence);
    struct Handle { double speed = 0; double influence = 0; };
    Handle inHandle(int index) const; Handle outHandle(int index) const;
    bool operator==(const Param &) const = default;
};
QJsonArray keyframeToJson(const Keyframe &key);
bool keyframeFromJson(const QJsonArray &array, Keyframe &key);
struct Effect;
namespace effects {
bool applyRove(Effect &effect);
}

struct Effect {
    QString type;
    bool enabled = true;
    QMap<QString, Param> params;
    QVariantMap strings;
    double param(const QString &key, double time) const;
    static QString colorChannel(const QString &key, int channel);
    bool colorAnimated(const QString &key) const;
    QColor colorAt(const QString &key, double time, const QString &fallback = QStringLiteral("#ffffff")) const;
    void setColorKey(const QString &key, double time, const QColor &color); void clearColorKeys(const QString &key);
    QVector<double> colorKeyTimes(const QString &key) const;
    bool hasColorKeys() const;
    void resolveColors(double time);
    bool operator==(const Effect &) const = default;
};
struct ParamDef {
    QString key;
    QString label;
    double defaultValue = 0;
    double min = -1e6;
    double max = 1e6;
    double step = 1;
    int decimals = 1;
    QString suffix;
    QStringList choices;
    bool animatable = true;
};
struct StringDef {
    QString key;
    QString label;
    QString defaultValue;
    QString kind;
    QStringList choices;
};
struct EffectDef {
    QString type;
    QString name;
    QString category;
    bool video = true;
    bool intrinsic = false;
    QVector<ParamDef> params;
    QVector<StringDef> strings;
    bool layer = false;
};
namespace effects {
QStringList blendModeNames();
bool isLayer(const QString &type);
enum Blend { Normal = 0, Dissolve, Darken, Multiply, ColorBurn, LinearBurn, DarkerColor, Lighten, Screen, ColorDodge,
             LinearDodge, LighterColor, Overlay, SoftLight, HardLight, VividLight, LinearLight, PinLight, HardMix,
             Difference, Exclusion, Subtract, Divide, Hue, Saturation, Color, Luminosity };
const QVector<EffectDef> &catalog();
int addPlugins(const QVector<EffectDef> &defs);
bool gradesColor(const QString &type);
QString colorAwareness(const QString &type, QString *note = nullptr);
bool masksAsStyle(const QString &type);
constexpr int kMaxMasks = 4;
QString maskKey(int slot, QLatin1StringView suffix);
void maskShapeAt(const Effect &effect, int slot, double time, QVector<QPointF> *points, QVector<QPointF> *handles);
void setMaskShape(Effect &effect, int slot, double time, const QString &points);
QString formatShapeKeys(const QVector<QPair<double, QString>> &keys);
QVector<QPair<double, QString>> parseShapeKeys(const QString &text);
bool hasMask(const Effect &effect, double time);
QVector<int> adjustmentMasks(const QVector<Effect> &list, int index);
const EffectDef *find(const QString &type);
Effect make(const QString &type);
bool isObsoleteAudio(const QString &type);
QString missingName(const QString &type);
bool modernize(const Effect &effect, Effect *modern);
QString taskFolder(const EffectDef &def);
QVariantList catalogForQml();
QVariantMap defForQml(const QString &type);
QStringList searchAliases(const QString &type);
bool accelerated(const QString &type);
QStringList transitionTypes(bool video);
bool isTransitionType(const QString &type, bool video);
QString transitionName(const QString &type);
QString transitionCategory(const QString &type);
struct GraphicsOptions {
    bool ligatures = true;
    bool hindiDigits = false;
    bool smartQuotes = false;
    bool rightToLeft = false;
    int textJoin = 1;
    double miterLimit = 4;
    int textCap = 1;
    bool backgroundPerLine = false;
    int shapeJoin = 0;
    int shapeCap = 0;
    QString defaultFont = "Noto Sans";
    QString missingFont = "Noto Sans";
    QString emojiFont = "Noto Color Emoji";
    QString captionFont = "Noto Sans";
};
GraphicsOptions graphicsOptions();
void setGraphicsOptions(const GraphicsOptions &options);
int graphicsGeneration();
QString shapeText(const QString &text);
}

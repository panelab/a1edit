#include "fx_modern.h"

#include "glslmath.h"
#include "parallel.h"

#include <QCoreApplication>
#include <QHash>
#include <QRandomGenerator>
#include <QSet>
#include <QTransform>
#include <QtMath>
#include <algorithm>
#include <cmath>

// The software twin of modernfx.frag: the same GLSL file compiled as C++
// inside a struct that provides what the shader's globals do (info, p[24],
// src() and src1()). Being in glslmath's namespace, its calls find the
// float built-ins there first, as the shader's find GLSL's.
namespace glslmath {
namespace modernfx_cpu {

struct Shader {
    vec4 info, info2;
    vec4 p[24];
    Sampler s0, s1;
    bool hasS1 = false;
    vec4 src(vec2 q) const { return s0.sample(q); }
    vec4 src1(vec2 q) const { return hasS1 ? s1.sample(q) : vec4(0.0f); }
#define MF_CONST const
#include "shaders/modernfx.glsl"
#undef MF_CONST
};

}
}

namespace modernfx {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

enum Kind {
    BokehBlur = 100, ChannelBlur, CompoundBlur, FocusBlur, RadialBlur, ZoomBlur, Sharpen,
    GradientTint = 110, Fill, Gradient, Magnify,
    EchoGlow = 120, EdgeGlow, Glint, LensFlare, LightLeaks, RgbSplit, VolumetricRays, WonderGlow, LightSweep,
    BevelAlpha = 130, LongShadow, Mosaic, Posterize, Strobe, Emboss, BevelEmboss,
    RoundedCrop = 140, Stroke, MotionTile, Rotate3D,
};

const QHash<QString, int> &kinds()
{
    static const QHash<QString, int> map{
        {"bokehBlur", BokehBlur}, {"channelBlurModern", ChannelBlur}, {"compoundBlurModern", CompoundBlur},
        {"focusBlur", FocusBlur}, {"radialBlur", RadialBlur}, {"zoomBlur", ZoomBlur}, {"sharpenModern", Sharpen},
        {"gradientTint", GradientTint}, {"fill", Fill}, {"gradient", Gradient}, {"magnifyModern", Magnify},
        {"echoGlow", EchoGlow}, {"edgeGlow", EdgeGlow}, {"glint", Glint}, {"lensFlareModern", LensFlare},
        {"lightLeaks", LightLeaks}, {"rgbSplit", RgbSplit}, {"volumetricRays", VolumetricRays}, {"wonderGlow", WonderGlow}, {"lightSweepFx", LightSweep},
        {"bevelAlphaModern", BevelAlpha}, {"longShadow", LongShadow}, {"mosaicModern", Mosaic},
        {"posterizeModern", Posterize}, {"strobeLightModern", Strobe}, {"embossModern", Emboss},
        {"bevelEmboss", BevelEmboss}, {"roundedCrop", RoundedCrop}, {"stroke", Stroke}, {"motionTile", MotionTile},
        {"rotate3D", Rotate3D}};
    return map;
}

QStringList trackChoices()
{
    QStringList list{tr("None")};
    for (int i = 1; i <= 12; ++i)
        list << tr("Video %1").arg(i);
    return list;
}

// Number params: key, label, default, min, max, step, decimals, suffix.
ParamDef num(const char *key, const QString &label, double value, double min, double max, double step = 1, int decimals = 1,
             const QString &suffix = QString())
{
    return {key, label, value, min, max, step, decimals, suffix};
}
ParamDef choice(const char *key, const QString &label, double value, const QStringList &choices)
{
    return {key, label, value, 0, double(choices.size() - 1), 1, 0, "", choices, false};
}
ParamDef toggle(const char *key, const QString &label, bool on)
{
    return {key, label, on ? 1.0 : 0.0, 0, 1, 1, 0, "", {}, false};
}
StringDef color(const char *key, const QString &label, const char *value) { return {key, label, value, "color"}; }

void put(layerfx::Pass &pass, int vec, double a, double b = 0, double c = 0, double d = 0)
{
    pass.p[vec * 4] = float(a);
    pass.p[vec * 4 + 1] = float(b);
    pass.p[vec * 4 + 2] = float(c);
    pass.p[vec * 4 + 3] = float(d);
}
void putColor(layerfx::Pass &pass, int vec, const QColor &c, double w = 0) { put(pass, vec, c.redF(), c.greenF(), c.blueF(), w); }

// A hash of an integer to 0..1, for the flashes' variation.
double hash01(quint32 x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return double(x) / 4294967295.0;
}

double ease(int easing, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    switch (easing) {
    case 1: return t * t;
    case 2: return 1 - (1 - t) * (1 - t);
    case 3: return t * t * (3 - 2 * t);
    default: return t;
    }
}

}

bool handles(const QString &type) { return kinds().contains(type); }

int inputTrack(const Effect &effect, double time)
{
    if (effect.type == "bokehBlur")
        return int(effect.param("customShape", time));
    if (effect.type == "compoundBlurModern")
        return int(effect.param("blurLayer", time));
    return 0;
}

QStringList pointKeys(const QString &type)
{
    static const QHash<QString, QStringList> points{
        {"focusBlur", {"centerX,centerY"}}, {"radialBlur", {"centerX,centerY"}}, {"zoomBlur", {"centerX,centerY"}},
        {"gradientTint", {"centerX,centerY"}}, {"gradient", {"centerX,centerY"}}, {"magnifyModern", {"centerX,centerY"}},
        {"lensFlareModern", {"centerX,centerY"}}, {"rgbSplit", {"centerX,centerY"}}, {"volumetricRays", {"centerX,centerY"}},
        {"motionTile", {"centerX,centerY"}}};
    return points.value(type);
}

QVariantMap surprise(const QString &type, quint32 seed)
{
    QVariantMap out;
    if (!handles(type))
        return out;
    const QVector<EffectDef> defs = effectDefs();
    const auto def = std::find_if(defs.begin(), defs.end(), [&](const EffectDef &d) { return d.type == type; });
    if (def == defs.end())
        return out;
    QRandomGenerator random(seed);
    const auto between = [&](double a, double b) { return a + (b - a) * random.generateDouble(); };
    for (const ParamDef &p : def->params) {
        const QString &key = p.key;
        // The layer it reads and Show Back are choices, not looks.
        if (key == "customShape" || key == "blurLayer" || key == "showBack" || key.startsWith(QLatin1String("cop")))
            continue; // the Copies are a choice too (and a cost)
        double v;
        if (!p.choices.isEmpty())
            v = random.bounded(int(p.choices.size()));
        else if (p.max - p.min <= 1 && p.step >= 1)
            v = random.bounded(2);
        else if (key == "centerX" || key == "centerY")
            v = p.defaultValue * between(0.6, 1.4);
        else if (p.suffix == "°")
            v = between(-180, 180);
        else if (key == "seed")
            v = random.bounded(1000);
        else if (p.defaultValue > 0)
            v = between(std::max(p.min, p.defaultValue * 0.4), std::min(p.max, p.defaultValue * 2.5));
        else
            v = between(p.min, p.min + (p.max - p.min) * 0.25);
        out.insert(key, p.decimals == 0 ? std::round(v) : std::round(v * 100) / 100);
    }
    for (const StringDef &s : def->strings)
        if (s.kind == "color")
            out.insert(s.key, QColor::fromHsvF(float(random.generateDouble()), float(between(0.4, 1)), float(between(0.75, 1))).name());
    return out;
}

QVector<EffectDef> effectDefs()
{
    const QString blur = "Video Effects/Blur & Sharpen", colorCat = "Video Effects/Color Correction";
    const QString generate = "Video Effects/Generate", lights = "Video Effects/Lights & Glows";
    const QString stylize = "Video Effects/Stylize", transform = "Video Effects/Transform", distort = "Video Effects/Distort";
    const QStringList iris{tr("Circle"), tr("Triangle"), tr("Square"), tr("Pentagon"), tr("Hexagon"), tr("Heptagon"), tr("Octagon")};
    const QStringList blends{tr("Normal"), tr("Add"), tr("Screen"), tr("Multiply"), tr("Overlay"), tr("Soft Light"),
                             tr("Hard Light"), tr("Color")};
    const QStringList tracks = trackChoices();
    auto center = [](double x = 960, double y = 540) {
        return QVector<ParamDef>{num("centerX", tr("Center X"), x, -20000, 20000), num("centerY", tr("Center Y"), y, -20000, 20000)};
    };
    QVector<EffectDef> d;

    // ---- Blur & Sharpen
    d.append({"bokehBlur", tr("Bokeh Blur"), blur, true, false,
              {num("radius", tr("Blur Radius"), 20, 0, 500, 0.5), choice("iris", tr("Iris Shape"), 4, iris),
               num("rotation", tr("Iris Rotation"), 0, -360, 360, 1, 0, "°"),
               num("boost", tr("Highlight Boost"), 40, 0, 100, 0.5, 1, " %"),
               num("threshold", tr("Highlight Threshold"), 75, 0, 100, 0.5, 1, " %"),
               choice("customShape", tr("Custom Iris Layer"), 0, tracks)}, {}});
    d.append({"channelBlurModern", tr("Channel Blur"), blur, true, false,
              {choice("mode", tr("Color Mode"), 0, {tr("RGB"), tr("HSV"), tr("YUV")}),
               num("c1", tr("Red / Hue / Y Blurriness"), 0, 0, 500, 0.5), num("c2", tr("Green / Saturation / U Blurriness"), 0, 0, 500, 0.5),
               num("c3", tr("Blue / Value / V Blurriness"), 0, 0, 500, 0.5), num("alpha", tr("Alpha Blurriness"), 0, 0, 500, 0.5)}, {}});
    d.append({"compoundBlurModern", tr("Compound Blur"), blur, true, false,
              {choice("blurLayer", tr("Blur Layer"), 0, tracks), num("maxBlur", tr("Maximum Blur"), 20, 0, 500, 0.5),
               toggle("invert", tr("Invert Blur"), false)}, {}});
    d.append({"focusBlur", tr("Focus Blur"), blur, true, false,
              center() + QVector<ParamDef>{choice("type", tr("Focus Type"), 0, {tr("Rectangle"), tr("Round"), tr("Tilt Shift")}),
                                           num("width", tr("Focus Width"), 900, 0, 20000), num("height", tr("Focus Height"), 500, 0, 20000),
                                           num("angle", tr("Angle"), 0, -360, 360, 1, 0, "°"),
                                           num("blurriness", tr("Blurriness"), 30, 0, 500, 0.5), num("feather", tr("Feather"), 200, 0, 5000)},
              {}});
    d.append({"radialBlur", tr("Radial Blur"), blur, true, false,
              QVector<ParamDef>{num("amount", tr("Amount"), 10, 0, 360, 0.5, 1, "°")} + center()
                  + QVector<ParamDef>{num("inner", tr("Sharp Radius"), 0, 0, 20000), num("feather", tr("Feather"), 300, 0, 20000),
                                      num("slices", tr("Slices"), 0, 0, 64, 1, 0)}, {}});
    d.append({"zoomBlur", tr("Zoom Blur"), blur, true, false,
              QVector<ParamDef>{num("amount", tr("Amount"), 20, 0, 200, 0.5, 1, " %")} + center()
                  + QVector<ParamDef>{num("inner", tr("Sharp Radius"), 0, 0, 20000), num("feather", tr("Feather"), 300, 0, 20000),
                                      choice("direction", tr("Direction"), 0, {tr("Both"), tr("In"), tr("Out")})}, {}});
    d.append({"sharpenModern", tr("Sharpen"), blur, true, false,
              {num("amount", tr("Amount"), 100, 0, 500, 1, 0, " %"), num("radius", tr("Radius"), 1.5, 0.5, 20, 0.1, 1),
               num("threshold", tr("Edge Threshold"), 0, 0, 100, 0.5, 1, " %")}, {}});

    // ---- Color Correction
    d.append({"gradientTint", tr("Gradient Tint"), colorCat, true, false,
              QVector<ParamDef>{choice("type", tr("Type"), 0, {tr("Linear"), tr("Radial"), tr("Luma")}),
                                num("angle", tr("Angle"), 90, -360, 360, 1, 0, "°")}
                  + center() + QVector<ParamDef>{num("length", tr("Length"), 1080, 1, 20000), num("feather", tr("Feather"), 100, 0, 100, 0.5, 1, " %"),
                                                 choice("blendMode", tr("Blend Mode"), 7, blends),
                                                 num("amount", tr("Amount"), 100, 0, 100, 0.5, 1, " %")},
              {color("startColor", tr("Start Color"), "#1d3fb8"), color("endColor", tr("End Color"), "#f0a020")}});

    // ---- Generate
    d.append({"fill", tr("Fill"), generate, true, false,
              {num("opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %"), toggle("invert", tr("Invert"), false)},
              {color("color", tr("Color"), "#e03030")}});
    d.append({"gradient", tr("Gradient"), generate, true, false,
              QVector<ParamDef>{choice("type", tr("Type"), 0, {tr("Linear"), tr("Radial")}), num("angle", tr("Angle"), 90, -360, 360, 1, 0, "°")}
                  + center()
                  + QVector<ParamDef>{num("length", tr("Length"), 1080, 1, 20000), num("repeats", tr("Repeats"), 1, 1, 50, 1, 0),
                                      toggle("mirror", tr("Mirror Repeats"), false), num("feather", tr("Feather"), 100, 0, 100, 0.5, 1, " %"),
                                      num("grain", tr("Grain"), 10, 0, 100, 0.5, 1, " %"),
                                      choice("depth", tr("Color Depth"), 1, {tr("8-bit"), tr("Dithered")}),
                                      num("blend", tr("Blend With Original"), 0, 0, 100, 0.5, 1, " %")},
              {color("toneColor", tr("Tone Color"), "#ffffff"), color("ambientColor", tr("Ambient Color"), "#000000")}});

    // ---- Distort
    d.append({"magnifyModern", tr("Magnify"), distort, true, false,
              center() + QVector<ParamDef>{choice("shape", tr("Shape"), 0, {tr("Circle"), tr("Square")}),
                                           num("size", tr("Size"), 200, 1, 5000), num("magnification", tr("Magnification"), 200, 10, 2000, 1, 0, " %"),
                                           num("softness", tr("Edge Softness"), 0, 0, 1000), num("border", tr("Border Width"), 0, 0, 500),
                                           num("shadowOpacity", tr("Shadow Opacity"), 0, 0, 100, 0.5, 1, " %"),
                                           num("shadowDistance", tr("Shadow Distance"), 12, 0, 1000),
                                           num("shadowSoftness", tr("Shadow Softness"), 16, 0, 1000)},
              {color("borderColor", tr("Border Color"), "#ffffff")}});

    // ---- Lights & Glows
    d.append({"echoGlow", tr("Echo Glow"), lights, true, false,
              {num("threshold", tr("Threshold"), 60, 0, 100, 0.5, 1, " %"), num("radius", tr("Radius"), 20, 0, 500),
               num("intensity", tr("Intensity"), 1.5, 0, 10, 0.05, 2), num("echoes", tr("Echoes"), 4, 1, 6, 1, 0),
               num("direction", tr("Direction"), 0, -360, 360, 1, 0, "°"), num("distance", tr("Echo Distance"), 30, 0, 1000),
               num("decay", tr("Decay"), 60, 0, 100, 0.5, 1, " %"), num("colorize", tr("Colorize"), 50, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Glow Color"), "#ff9a40")}});
    d.append({"edgeGlow", tr("Edge Glow"), lights, true, false,
              {num("threshold", tr("Edge Threshold"), 10, 0, 100, 0.5, 1, " %"), num("radius", tr("Radius"), 8, 0, 500),
               num("intensity", tr("Intensity"), 1.5, 0, 10, 0.05, 2), toggle("useAlpha", tr("Alpha Edges"), false)},
              {color("color", tr("Glow Color"), "#40c8ff")}});
    d.append({"glint", tr("Glint"), lights, true, false,
              {num("threshold", tr("Threshold"), 80, 0, 100, 0.5, 1, " %"), num("length", tr("Ray Length"), 60, 0, 2000),
               num("intensity", tr("Intensity"), 2, 0, 20, 0.05, 2), num("rays", tr("Rays"), 4, 2, 8, 1, 0),
               num("angle", tr("Angle"), 45, -360, 360, 1, 0, "°")},
              {color("color", tr("Color"), "#ffffff")}});
    d.append({"lensFlareModern", tr("Lens Flare"), lights, true, false,
              center(560, 300) + QVector<ParamDef>{choice("shape", tr("Flare Shape"), 0, {tr("Classic"), tr("Anamorphic"), tr("Starburst"), tr("Ring")}),
                                                   num("brightness", tr("Brightness"), 100, 0, 300, 0.5, 1, " %"),
                                                   num("streak", tr("Streak Intensity"), 50, 0, 200, 0.5, 1, " %"),
                                                   num("streakAngle", tr("Streak Angle"), 0, -360, 360, 1, 0, "°")},
              {color("color", tr("Color"), "#ffd9a0")}});
    d.append({"lightLeaks", tr("Light Leaks"), lights, true, false,
              {num("amount", tr("Amount"), 70, 0, 100, 0.5, 1, " %"), num("scale", tr("Scale"), 1.5, 0.1, 10, 0.05, 2),
               num("speed", tr("Speed"), 1, 0, 10, 0.05, 2), num("flare", tr("Flare"), 50, 0, 100, 0.5, 1, " %"),
               num("seed", tr("Random Seed"), 0, 0, 1000, 1, 0)},
              {color("color1", tr("Color 1"), "#ff5a1f"), color("color2", tr("Color 2"), "#ffd23f")}});
    // Premiere 25.5's light sweep on titles: a band of light crosses the
    // layer's shape. Manual follows Position (keyframe it); Once and
    // Repeat run it on their own from the clip's start.
    d.append({"lightSweepFx", tr("Light Sweep"), lights, true, false,
              {choice("mode", tr("Sweep"), 1, {tr("Manual"), tr("Once"), tr("Repeat")}),
               num("position", tr("Position"), 50, 0, 100, 0.5, 1, " %"),
               num("delay", tr("Delay"), 0.2, 0, 3600, 0.05, 2, " s"), num("duration", tr("Duration"), 1, 0.05, 60, 0.05, 2, " s"),
               num("gap", tr("Repeat Gap"), 1.5, 0, 3600, 0.05, 2, " s"),
               num("angle", tr("Angle"), 20, -360, 360, 1, 0, "°"), num("width", tr("Width"), 90, 1, 5000),
               num("softness", tr("Softness"), 60, 0, 100, 0.5, 1, " %"), num("intensity", tr("Intensity"), 80, 0, 300, 0.5, 1, " %"),
               toggle("shapeOnly", tr("Only on the Shape"), true)},
              {color("color", tr("Color"), "#ffffff")}});
    d.append({"rgbSplit", tr("RGB Split"), lights, true, false,
              QVector<ParamDef>{choice("mode", tr("Mode"), 0, {tr("Directional"), tr("Radial")}),
                                num("amount", tr("Amount"), 8, 0, 500, 0.5), num("angle", tr("Angle"), 0, -360, 360, 1, 0, "°")}
                  + center() + QVector<ParamDef>{num("mix", tr("Mix"), 100, 0, 100, 0.5, 1, " %")}, {}});
    d.append({"volumetricRays", tr("Volumetric Rays"), lights, true, false,
              center(960, 300) + QVector<ParamDef>{num("length", tr("Ray Length"), 40, 0, 100, 0.5, 1, " %"),
                                                   num("intensity", tr("Intensity"), 1.5, 0, 10, 0.05, 2),
                                                   num("threshold", tr("Threshold"), 60, 0, 100, 0.5, 1, " %"),
                                                   num("decay", tr("Decay"), 70, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Color"), "#fff2d0")}});
    d.append({"wonderGlow", tr("Wonder Glow"), lights, true, false,
              {num("threshold", tr("Threshold"), 50, 0, 100, 0.5, 1, " %"), num("radius", tr("Radius"), 60, 0, 1000),
               num("intensity", tr("Intensity"), 1.2, 0, 10, 0.05, 2), num("saturation", tr("Saturation"), 150, 0, 400, 1, 0, " %"),
               num("colorize", tr("Colorize"), 0, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Glow Color"), "#ffb0e0")}});

    // ---- Stylize
    d.append({"bevelAlphaModern", tr("Bevel Alpha"), stylize, true, false,
              {num("thickness", tr("Edge Thickness"), 6, 0, 200, 0.5), num("angle", tr("Light Angle"), -45, -360, 360, 1, 0, "°"),
               num("intensity", tr("Light Intensity"), 40, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Light Color"), "#ffffff")}});
    d.append({"longShadow", tr("Long Shadow"), stylize, true, false,
              {num("angle", tr("Angle"), 45, -360, 360, 1, 0, "°"), num("length", tr("Length"), 400, 0, 5000),
               num("opacity", tr("Opacity"), 60, 0, 100, 0.5, 1, " %"), num("fade", tr("Fade"), 50, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Color"), "#000000")}});
    d.append({"mosaicModern", tr("Mosaic"), stylize, true, false,
              {choice("type", tr("Type"), 0, {tr("Grid"), tr("Hexagon"), tr("Polygon")}), num("cell", tr("Cell Size"), 40, 2, 1000),
               num("softness", tr("Softness"), 0, 0, 100, 0.5, 1, " %"), num("seed", tr("Random Seed"), 0, 0, 1000, 1, 0)}, {}});
    d.append({"posterizeModern", tr("Posterize"), stylize, true, false,
              {num("steps", tr("Steps"), 6, 2, 64, 1, 0), num("phase", tr("Phase Shift"), 0, 0, 3, 0.01, 2),
               num("saturation", tr("Saturation"), 100, 0, 300, 1, 0, " %"), num("exposure", tr("Exposure"), 0, -4, 4, 0.05, 2),
               num("amount", tr("Amount"), 100, 0, 100, 0.5, 1, " %"), num("alphaSteps", tr("Posterize Alpha Steps"), 0, 0, 64, 1, 0)}, {}});
    d.append({"strobeLightModern", tr("Strobe Light"), stylize, true, false,
              {num("duration", tr("Flash Duration"), 0.1, 0.01, 60, 0.01, 2, " s"), num("gap", tr("Gap"), 0.4, 0, 60, 0.01, 2, " s"),
               choice("easing", tr("Easing"), 0, {tr("None"), tr("Ease In"), tr("Ease Out"), tr("Ease In-Out")}),
               num("intensity", tr("Intensity"), 100, 0, 100, 0.5, 1, " %"), num("variation", tr("Variation"), 0, 0, 100, 0.5, 1, " %"),
               num("hueVariation", tr("Hue Variation"), 0, 0, 100, 0.5, 1, " %"),
               choice("mode", tr("Strobe"), 0, {tr("Color"), tr("Transparent")}), num("seed", tr("Random Seed"), 0, 0, 1000, 1, 0)},
              {color("color", tr("Base Color"), "#ffffff")}});
    d.append({"embossModern", tr("Emboss"), stylize, true, false,
              {num("amount", tr("Amount"), 3, 0, 20, 0.05, 2), num("angle", tr("Light Angle"), 45, -360, 360, 1, 0, "°"),
               num("softness", tr("Softness"), 2, 0.5, 50, 0.1, 1), num("refraction", tr("Refraction"), 0, 0, 100, 0.5, 1, " %"),
               choice("blendMode", tr("Blend Mode"), 4, blends), num("colorize", tr("Colorize"), 0, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Custom Color"), "#c8a070")}});
    d.append({"bevelEmboss", tr("Bevel & Emboss"), stylize, true, false,
              {choice("style", tr("Style"), 0, {tr("Inner Bevel"), tr("Outer Bevel"), tr("Emboss"), tr("Pillow Emboss")}),
               num("size", tr("Size"), 8, 0, 200, 0.5), num("depth", tr("Depth"), 100, 0, 1000, 1, 0, " %"),
               num("angle", tr("Angle"), -45, -360, 360, 1, 0, "°"), num("softness", tr("Soften"), 2, 0, 100, 0.5),
               num("highlightOpacity", tr("Highlight Opacity"), 75, 0, 100, 0.5, 1, " %"),
               num("shadowOpacity", tr("Shadow Opacity"), 75, 0, 100, 0.5, 1, " %")},
              {color("highlight", tr("Highlight Color"), "#ffffff"), color("shadow", tr("Shadow Color"), "#000000")}});

    // ---- Transform
    d.append({"roundedCrop", tr("Rounded Crop"), transform, true, false,
              {num("left", tr("Left"), 0, 0, 100, 0.2, 1, " %"), num("top", tr("Top"), 0, 0, 100, 0.2, 1, " %"),
               num("right", tr("Right"), 0, 0, 100, 0.2, 1, " %"), num("bottom", tr("Bottom"), 0, 0, 100, 0.2, 1, " %"),
               num("radius", tr("Corner Radius"), 60, 0, 5000), num("feather", tr("Feather"), 1, 0, 500)}, {}});
    d.append({"stroke", tr("Stroke"), transform, true, false,
              {num("width", tr("Width"), 6, 0, 200, 0.5), choice("position", tr("Position"), 0, {tr("Outside"), tr("Center"), tr("Inside")}),
               num("opacity", tr("Opacity"), 100, 0, 100, 0.5, 1, " %")},
              {color("color", tr("Color"), "#ffffff")}});
    d.append({"motionTile", tr("Motion Tile"), transform, true, false,
              center() + QVector<ParamDef>{num("tileWidth", tr("Tile Width"), 50, 1, 1000, 0.5, 1, " %"),
                                           num("tileHeight", tr("Tile Height"), 50, 1, 1000, 0.5, 1, " %"),
                                           toggle("mirror", tr("Mirror Edges"), false), num("phase", tr("Phase"), 0, -1000, 1000, 1, 0, "°"),
                                           toggle("horizontalPhase", tr("Horizontal Phase Shift"), false),
                                           // Copies (Clone To Transform): drawn by the compositor.
                                           num("copies", tr("Copies"), 0, 0, 16, 1, 0),
                                           num("copyDelay", tr("Copy Delay"), 4, 0, 120, 1, 0, tr(" frames")),
                                           num("copyX", tr("Copy Offset X"), 0, -4000, 4000, 1, 0, " px"),
                                           num("copyY", tr("Copy Offset Y"), 0, -4000, 4000, 1, 0, " px"),
                                           num("copyFade", tr("Copy Fade"), 20, 0, 100, 0.5, 1, " %")}, {}});
    d.append({"rotate3D", tr("3D Rotate"), transform, true, false,
              {num("rotateX", tr("X Rotation"), 0, -36000, 36000, 0.5, 1, "°"), num("rotateY", tr("Y Rotation"), 0, -36000, 36000, 0.5, 1, "°"),
               num("rotateZ", tr("Z Rotation"), 0, -36000, 36000, 0.5, 1, "°"),
               num("perspective", tr("Perspective"), 50, 0, 100, 0.5, 1, " %"), toggle("showBack", tr("Show Back"), true)}, {}});
    return d;
}

void add(QVector<layerfx::Pass> &passes, const Effect &e, const layerfx::Context &c)
{
    const int kind = kinds().value(e.type);
    if (!kind)
        return;
    const double t = c.time;
    auto p = [&](const char *key) { return e.param(key, t); };
    auto col = [&](const char *key, const char *fallback) { return e.colorAt(key, t, fallback); };
    const double W = std::max(1.0, c.frame.width()), H = std::max(1.0, c.frame.height());
    const double rad = M_PI / 180;
    // Frame pixels to units (the layer's height).
    auto u = [&](const char *key) { return p(key) / H; };
    auto cx = [&] { return p("centerX") / W; };
    auto cy = [&] { return p("centerY") / H; };
    layerfx::Pass pass;
    pass.kind = kind;

    switch (kind) {
    case BokehBlur: {
        static const int sides[7] = {0, 3, 4, 5, 6, 7, 8};
        if (p("radius") <= 0)
            return;
        put(pass, 0, u("radius"), sides[std::clamp(int(p("iris")), 0, 6)], p("rotation") * rad, p("boost") / 100);
        put(pass, 1, p("customShape") >= 1 ? 1 : 0, p("threshold") / 100);
        break;
    }
    case ChannelBlur:
        if (p("c1") <= 0 && p("c2") <= 0 && p("c3") <= 0 && p("alpha") <= 0)
            return;
        put(pass, 0, u("c1"), u("c2"), u("c3"), u("alpha"));
        put(pass, 1, std::clamp(int(p("mode")), 0, 2));
        break;
    case CompoundBlur:
        if (p("maxBlur") <= 0)
            return;
        put(pass, 0, u("maxBlur"), p("invert") >= 0.5 ? 1 : 0, p("blurLayer") >= 1 ? 0 : 1);
        break;
    case FocusBlur:
        if (p("blurriness") <= 0)
            return;
        put(pass, 0, cx(), cy(), p("width") / 2 / H, p("height") / 2 / H);
        put(pass, 1, u("blurriness"), u("feather"), std::clamp(int(p("type")), 0, 2), p("angle") * rad);
        break;
    case RadialBlur:
        if (p("amount") <= 0)
            return;
        put(pass, 0, cx(), cy(), p("amount") * rad, u("inner"));
        put(pass, 1, u("feather"), std::floor(p("slices")));
        break;
    case ZoomBlur:
        if (p("amount") <= 0)
            return;
        put(pass, 0, cx(), cy(), p("amount") / 100, u("inner"));
        put(pass, 1, u("feather"), 0, std::clamp(int(p("direction")), 0, 2));
        break;
    case Sharpen:
        if (p("amount") <= 0)
            return;
        put(pass, 0, p("amount") / 100, u("radius"), p("threshold") / 100 * 0.25);
        break;
    case GradientTint:
        if (p("amount") <= 0)
            return;
        put(pass, 0, std::clamp(int(p("type")), 0, 2), p("angle") * rad, 0, p("feather") / 100);
        putColor(pass, 1, col("startColor", "#1d3fb8"));
        putColor(pass, 2, col("endColor", "#f0a020"));
        put(pass, 3, cx(), cy(), u("length"));
        put(pass, 4, std::clamp(int(p("blendMode")), 0, 7), p("amount") / 100);
        break;
    case Fill:
        if (p("opacity") <= 0)
            return;
        putColor(pass, 0, col("color", "#e03030"), p("opacity") / 100);
        put(pass, 1, p("invert") >= 0.5 ? 1 : 0);
        break;
    case Gradient:
        if (p("blend") >= 100)
            return;
        put(pass, 0, std::clamp(int(p("type")), 0, 1), p("angle") * rad, std::max(1.0, std::floor(p("repeats"))), p("feather") / 100);
        putColor(pass, 1, col("toneColor", "#ffffff"));
        putColor(pass, 2, col("ambientColor", "#000000"));
        put(pass, 3, cx(), cy(), u("length"), p("grain") / 100);
        put(pass, 4, p("depth") >= 0.5 ? 1 : 0, p("blend") / 100);
        put(pass, 5, p("mirror") >= 0.5 ? 1 : 0);
        break;
    case Magnify:
        put(pass, 0, cx(), cy(), u("size"), std::max(0.1, p("magnification") / 100));
        put(pass, 1, std::min(u("softness"), u("size")), u("border"), p("shadowOpacity") / 100, u("shadowDistance"));
        putColor(pass, 2, col("borderColor", "#ffffff"));
        put(pass, 3, u("shadowSoftness"), p("shape") >= 0.5 ? 1 : 0);
        break;
    case EchoGlow:
        if (p("intensity") <= 0)
            return;
        put(pass, 0, p("threshold") / 100, u("radius"), p("intensity"), std::clamp(std::floor(p("echoes")), 1.0, 6.0) - 1);
        put(pass, 1, p("direction") * rad, u("distance"), p("decay") / 100);
        putColor(pass, 2, col("color", "#ff9a40"), p("colorize") / 100);
        break;
    case EdgeGlow:
        if (p("intensity") <= 0)
            return;
        put(pass, 0, p("threshold") / 100 * 0.5, u("radius"), p("intensity"), p("useAlpha") >= 0.5 ? 1 : 0);
        putColor(pass, 1, col("color", "#40c8ff"));
        break;
    case Glint:
        if (p("intensity") <= 0 || p("length") <= 0)
            return;
        put(pass, 0, p("threshold") / 100, u("length"), p("intensity"), std::clamp(std::floor(p("rays")), 2.0, 8.0));
        put(pass, 1, p("angle") * rad);
        putColor(pass, 2, col("color", "#ffffff"));
        break;
    case LensFlare:
        if (p("brightness") <= 0)
            return;
        put(pass, 0, cx(), cy(), p("brightness") / 100, std::clamp(int(p("shape")), 0, 3));
        put(pass, 1, p("streak") / 100, p("streakAngle") * rad);
        putColor(pass, 2, col("color", "#ffd9a0"));
        break;
    case LightLeaks: {
        if (p("amount") <= 0 && p("flare") <= 0)
            return;
        const double time = c.seconds * p("speed"), seed = p("seed");
        // Now and then a flare blooms and fades, at a place that drifts.
        const double pulse = std::pow(std::max(0.0, std::sin(time * 0.9 + seed * 1.7)), 12.0);
        put(pass, 0, p("amount") / 100, p("scale"), time, seed);
        putColor(pass, 1, col("color1", "#ff5a1f"));
        putColor(pass, 2, col("color2", "#ffd23f"));
        put(pass, 3, p("flare") / 100 * pulse * 1.5, 0.5 + 0.4 * std::sin(time * 0.37 + seed), 0.3 + 0.2 * std::cos(time * 0.23 + seed * 0.5));
        break;
    }
    case RgbSplit: {
        if (p("amount") <= 0 || p("mix") <= 0)
            return;
        const bool radial = p("mode") >= 0.5;
        if (radial)
            put(pass, 0, p("amount") / 1000, 0, 1, p("mix") / 100);
        else
            put(pass, 0, std::cos(p("angle") * rad) * u("amount"), std::sin(p("angle") * rad) * u("amount"), 0, p("mix") / 100);
        put(pass, 1, cx(), cy());
        // Directional offsets are in units: the shader turns x into uv.
        break;
    }
    case VolumetricRays:
        if (p("intensity") <= 0 || p("length") <= 0)
            return;
        put(pass, 0, cx(), cy(), p("length") / 100, p("intensity"));
        put(pass, 1, p("threshold") / 100, p("decay") / 100);
        putColor(pass, 2, col("color", "#fff2d0"));
        break;
    case LightSweep: {
        if (p("intensity") <= 0)
            return;
        // Where the band is, 0 (before the left edge) to 1 (past the right).
        double at = p("position") / 100;
        const int mode = std::clamp(int(p("mode")), 0, 2);
        if (mode > 0) {
            const double duration = std::max(0.05, p("duration"));
            double s = c.seconds - std::max(0.0, p("delay"));
            if (s < 0)
                return;
            if (mode == 2)
                s = std::fmod(s, duration + std::max(0.0, p("gap")));
            if (s >= duration)
                return;
            at = s / duration;
        }
        put(pass, 0, at, p("angle") * rad, std::max(0.001, u("width")), p("softness") / 100);
        putColor(pass, 1, col("color", "#ffffff"));
        put(pass, 2, p("intensity") / 100, p("shapeOnly") >= 0.5 ? 1 : 0);
        break;
    }
    case WonderGlow:
        if (p("intensity") <= 0)
            return;
        put(pass, 0, p("threshold") / 100, u("radius"), p("intensity"), p("saturation") / 100);
        putColor(pass, 1, col("color", "#ffb0e0"), p("colorize") / 100);
        break;
    case BevelAlpha:
        if (p("thickness") <= 0 || p("intensity") <= 0)
            return;
        put(pass, 0, u("thickness"), p("angle") * rad, p("intensity") / 100);
        putColor(pass, 1, col("color", "#ffffff"));
        break;
    case LongShadow:
        if (p("length") <= 0 || p("opacity") <= 0)
            return;
        put(pass, 0, p("angle") * rad, u("length"), p("opacity") / 100, p("fade") / 100);
        putColor(pass, 1, col("color", "#000000"));
        break;
    case Mosaic:
        put(pass, 0, u("cell"), std::clamp(int(p("type")), 0, 2), p("softness") / 100, p("seed"));
        break;
    case Posterize:
        if (p("amount") <= 0 && p("alphaSteps") < 2)
            return;
        put(pass, 0, std::floor(p("steps")), p("phase"), p("saturation") / 100, p("exposure"));
        put(pass, 1, p("amount") / 100, std::floor(p("alphaSteps")));
        break;
    case Strobe: {
        // Flash k starts at k (Duration + Gap); within it the level rises
        // by the easing and falls back by it.
        const double duration = std::max(0.01, p("duration")), period = duration + std::max(0.0, p("gap"));
        const double s = std::max(0.0, c.seconds);
        const quint32 index = quint32(std::floor(s / period));
        const double local = s - index * period;
        if (local >= duration)
            return;
        const double phase = local / duration;
        const int easing = std::clamp(int(p("easing")), 0, 3);
        const double envelope = easing == 0 ? 1.0 : ease(easing, 1 - std::abs(phase * 2 - 1));
        const quint32 seed = quint32(std::max(0.0, p("seed"))) * 2654435761U;
        const double level = p("intensity") / 100 * envelope * (1 - p("variation") / 100 * hash01(index ^ seed));
        if (level <= 0)
            return;
        QColor color = col("color", "#ffffff");
        if (p("hueVariation") > 0) {
            float h, sat, v;
            color.getHsvF(&h, &sat, &v);
            const double shift = (hash01(index * 7919U + seed + 1) - 0.5) * p("hueVariation") / 100;
            color = QColor::fromHsvF(float(std::fmod((h < 0 ? 0 : h) + shift + 1.0, 1.0)), std::max(sat, float(p("hueVariation") / 200)), v);
        }
        put(pass, 0, level, p("mode") >= 0.5 ? 1 : 0);
        putColor(pass, 1, color);
        break;
    }
    case Emboss:
        if (p("amount") <= 0)
            return;
        put(pass, 0, p("amount"), p("angle") * rad, u("softness"), p("refraction") / 100);
        put(pass, 1, std::clamp(int(p("blendMode")), 0, 7), p("colorize") / 100);
        putColor(pass, 2, col("color", "#c8a070"));
        break;
    case BevelEmboss:
        if (p("size") <= 0)
            return;
        put(pass, 0, u("size"), p("depth") / 100, p("angle") * rad, u("softness"));
        putColor(pass, 1, col("highlight", "#ffffff"), p("highlightOpacity") / 100);
        putColor(pass, 2, col("shadow", "#000000"), p("shadowOpacity") / 100);
        put(pass, 3, std::clamp(int(p("style")), 0, 3));
        break;
    case RoundedCrop:
        if (p("radius") <= 0 && p("left") <= 0 && p("top") <= 0 && p("right") <= 0 && p("bottom") <= 0)
            return;
        put(pass, 0, p("left") / 100, p("top") / 100, p("right") / 100, p("bottom") / 100);
        put(pass, 1, u("radius"), u("feather"));
        break;
    case Stroke:
        if (p("width") <= 0 || p("opacity") <= 0)
            return;
        put(pass, 0, u("width"), std::clamp(int(p("position")), 0, 2), p("opacity") / 100);
        putColor(pass, 1, col("color", "#ffffff"));
        break;
    case MotionTile:
        put(pass, 0, cx(), cy(), std::max(0.01, p("tileWidth") / 100), std::max(0.01, p("tileHeight") / 100));
        put(pass, 1, p("mirror") >= 0.5 ? 1 : 0, p("phase") / 360, p("horizontalPhase") >= 0.5 ? 1 : 0);
        if (std::abs(p("tileWidth") - 100) < 1e-6 && std::abs(p("tileHeight") - 100) < 1e-6 && std::abs(p("phase")) < 1e-6
            && std::abs(p("centerX") / W - 0.5) < 1e-6 && std::abs(p("centerY") / H - 0.5) < 1e-6)
            return;
        break;
    case Rotate3D: {
        const double ax = p("rotateX") * rad, ay = p("rotateY") * rad, az = p("rotateZ") * rad;
        if (std::abs(ax) < 1e-9 && std::abs(ay) < 1e-9 && std::abs(az) < 1e-9)
            return;
        // The plane turned about its center (Z, then Y, then X) and seen
        // through a lens that frames it exactly when it faces the viewer.
        // Perspective 0 is a long lens (nearly flat), 100 a wide one.
        const double focal = H * (12.0 - 10.5 * std::clamp(p("perspective"), 0.0, 100.0) / 100);
        const double cxr = std::cos(ax), sxr = std::sin(ax), cyr = std::cos(ay), syr = std::sin(ay), czr = std::cos(az), szr = std::sin(az);
        const double corners[4][2] = {{-W / 2, -H / 2}, {W / 2, -H / 2}, {W / 2, H / 2}, {-W / 2, H / 2}};
        QPolygonF quad;
        for (const auto &corner : corners) {
            double x = corner[0] * czr - corner[1] * szr, y = corner[0] * szr + corner[1] * czr, z = 0;
            const double x2 = x * cyr + z * syr, z2 = -x * syr + z * cyr;
            const double y3 = y * cxr - z2 * sxr, z3 = y * sxr + z2 * cxr;
            const double depth = focal + z3;
            if (depth < 1) {
                put(pass, 2, 0, 0, 0); // behind the lens: nothing shows
                passes.append(pass);
                return;
            }
            quad << QPointF((W / 2 + focal * x2 / depth) / W, (H / 2 + focal * y3 / depth) / H);
        }
        QTransform forward;
        bool invertible = false;
        QTransform inverse;
        if (QTransform::squareToQuad(quad, forward))
            inverse = forward.inverted(&invertible);
        if (!invertible) {
            put(pass, 2, 0, 0, 0);
            break;
        }
        // Make the w row positive inside the picture (at its middle).
        const QPointF mid = (quad[0] + quad[1] + quad[2] + quad[3]) / 4;
        const double sign = inverse.m13() * mid.x() + inverse.m23() * mid.y() + inverse.m33() < 0 ? -1 : 1;
        put(pass, 0, sign * inverse.m11(), sign * inverse.m21(), sign * inverse.m31());
        put(pass, 1, sign * inverse.m12(), sign * inverse.m22(), sign * inverse.m32());
        put(pass, 2, sign * inverse.m13(), sign * inverse.m23(), sign * inverse.m33());
        // The back faces the viewer when the corners wind the other way.
        double area = 0;
        for (int i = 0; i < 4; ++i)
            area += quad[i].x() * quad[(i + 1) % 4].y() - quad[(i + 1) % 4].x() * quad[i].y();
        put(pass, 3, area < 0 ? 1 : 0, p("showBack") >= 0.5 ? 1 : 0);
        break;
    }
    default:
        return;
    }
    passes.append(pass);
}

void run(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay, float *out)
{
    using namespace glslmath;
    modernfx_cpu::Shader shader;
    shader.info = vec4(float(pass.kind), float(w) / std::max(1, h), 1.0f / std::max(1, w), 1.0f / std::max(1, h));
    for (int i = 0; i < 24; ++i)
        shader.p[i] = vec4(pass.p[i * 4], pass.p[i * 4 + 1], pass.p[i * 4 + 2], pass.p[i * 4 + 3]);
    shader.s0 = Sampler{in, w, h};
    shader.s1 = Sampler{overlay, w, h};
    shader.hasS1 = overlay != nullptr;
    const int kind = pass.kind;
    parallelFor(h, qint64(w) * h * 16, [&](int first, int last) {
        for (int y = first; y < last; ++y)
            for (int x = 0; x < w; ++x) {
                const vec4 c = shader.modernFx(kind, vec2((x + 0.5f) / w, (y + 0.5f) / h));
                float *o = out + (size_t(y) * w + x) * 4;
                o[0] = c.x;
                o[1] = c.y;
                o[2] = c.z;
                o[3] = c.w;
            }
    });
}

}

#include "fx_modern.h"

#include "glslmath.h"
#include "parallel.h"
#include "taprows.h"
#include "wideloop.h"

#include <QCoreApplication>
#include <QHash>
#include <QRandomGenerator>
#include <QSet>
#include <QTransform>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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
    // The shader's loops, or the same sums over all their lookups at once.
    bool plain = false;
    vec4 disk(vec2 uv, float r) const;
    vec4 sweep(int kind, vec2 u, float amount) const;
    vec3 rays(vec2 uv) const;
#define MF_CONST const
#define MF_DISK disk
#define MF_SWEEP sweep
#define MF_RAYS rays
#include "shaders/modernfx.glsl"
#undef MF_CONST
#undef MF_DISK
#undef MF_SWEEP
#undef MF_RAYS
};

vec4 Shader::disk(vec2 uv, float r) const
{
    if (plain)
        return mfDisk(uv, r);
    struct Spiral { float x[33], y[33]; };
    static const Spiral spiral = [] {
        Spiral s;
        s.x[0] = s.y[0] = 0;
        for (int i = 0; i < 32; ++i) {
            const float rr = std::sqrt((float(i) + 0.5f) / 32.0f), a = float(i) * 2.39996323f;
            s.x[i + 1] = std::cos(a) * rr;
            s.y[i + 1] = std::sin(a) * rr;
        }
        return s;
    }();
    const float px = uv.x * s0.w - 0.5f, py = uv.y * s0.h - 0.5f, reach = r * s0.h;
    float x[33], y[33], sum[4];
    for (int i = 0; i < 33; ++i) {
        x[i] = px + spiral.x[i] * reach;
        y[i] = py + spiral.y[i] * reach;
    }
    taprows::sumPlaces(s0.px, s0.w, s0.h, x, y, 33, sum);
    return vec4(sum[0], sum[1], sum[2], sum[3]) / 33.0f;
}

vec4 Shader::sweep(int kind, vec2 u, float amount) const
{
    if (plain)
        return mfSweep(kind, u, amount);
    const float w = float(s0.w), h = float(s0.h), ox = p[0].x * w - 0.5f, oy = p[0].y * h - 0.5f, ux = u.x * h, uy = u.y * h;
    float x[32], y[32], sum[4];
    if (kind == 104) {
        // The angles are the same for every pixel past the feather.
        struct Turn { float amount = 0, c[32], s[32]; };
        thread_local Turn turn;
        if (turn.amount != amount) {
            for (int i = 0; i < 16; ++i) {
                const float a = amount * (float(i) / 31.0f - 0.5f);
                turn.c[i] = turn.c[31 - i] = std::cos(a);
                turn.s[i] = std::sin(a);
                turn.s[31 - i] = -turn.s[i];
            }
            turn.amount = amount;
        }
        const Turn &t = turn;
        for (int i = 0; i < 32; ++i) {
            x[i] = ox + t.c[i] * ux - t.s[i] * uy;
            y[i] = oy + t.s[i] * ux + t.c[i] * uy;
        }
    } else {
        const float from = p[1].z < 0.5f ? -0.5f : 0.0f, step = p[1].z >= 0.5f && p[1].z < 1.5f ? -1.0f / 31 : 1.0f / 31;
        for (int i = 0; i < 32; ++i) {
            const float k = 1 + amount * (from + float(i) * step);
            x[i] = ox + ux * k;
            y[i] = oy + uy * k;
        }
    }
    taprows::sumPlaces(s0.px, s0.w, s0.h, x, y, 32, sum);
    return vec4(sum[0], sum[1], sum[2], sum[3]) / 32.0f;
}

vec3 Shader::rays(vec2 uv) const
{
    if (plain)
        return mfRays(uv);
    const float w = float(s0.w), h = float(s0.h), px = uv.x * w - 0.5f, py = uv.y * h - 0.5f;
    const float tx = (p[0].x - uv.x) * w * p[0].z, ty = (p[0].y - uv.y) * h * p[0].z;
    float x[32], y[32], weight[32], sum[3], total = 0;
    for (int i = 0; i < 32; ++i) {
        const float s = float(i) * (1.0f / 31);
        x[i] = px + tx * s;
        y[i] = py + ty * s;
        weight[i] = 1 - s * p[1].y;
    }
    for (const float one : weight)
        total += one;
    taprows::sumBrightPlaces(s0.px, s0.w, s0.h, x, y, weight, p[1].x, 32, sum);
    return vec3(sum[0], sum[1], sum[2]) / std::max(total, 0.001f);
}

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

namespace {

A1_PIXEL_MATH_BEGIN
// One of Stroke's lookups for a run of pixels: the alpha between four
// texels, kept where it's the most (or the least) so far. `top` and
// `bottom` are the two rows, already moved to the lookup's column.
A1_WIDE_LOOP void strokeMost(const float *__restrict top, const float *__restrict bottom, float fx, float fy, float *__restrict most, int n)
{
    for (int i = 0; i < n; ++i) {
        const float a = top[i] + (top[i + 1] - top[i]) * fx, b = bottom[i] + (bottom[i + 1] - bottom[i]) * fx;
        const float v = a + (b - a) * fy;
        most[i] = most[i] < v ? v : most[i];
    }
}
A1_WIDE_LOOP void strokeLeast(const float *__restrict top, const float *__restrict bottom, float fx, float fy, float *__restrict least, int n)
{
    for (int i = 0; i < n; ++i) {
        const float a = top[i] + (top[i + 1] - top[i]) * fx, b = bottom[i] + (bottom[i + 1] - bottom[i]) * fx;
        const float v = a + (b - a) * fy;
        least[i] = v < least[i] ? v : least[i];
    }
}
A1_PIXEL_MATH_END

// Stroke as the shader does it (kind 141 in modernfx.glsl), a row at a time
// instead of a pixel at a time: the lookups sit at the same offsets from
// every pixel, only alpha is read, and tiles with one alpha all through
// their reach (nearly all of most pictures) are copied. 64 to 128 lookups
// of four RGBA texels per pixel took a second a 1080p frame.
void stroke(const layerfx::Pass &pass, const float *in, int w, int h, float *out)
{
    const float width = std::max(pass.p[0], 1.0f / h), position = pass.p[1], opacity = pass.p[2];
    const float reach = position < 0.5f ? width : position < 1.5f ? width * 0.5f : 0.0f;
    const float inward = position < 0.5f ? 0.0f : position < 1.5f ? width * 0.5f : width;
    struct Lookup { int dx, dy; float fx, fy; bool out; };
    std::vector<Lookup> lookups;
    // As far as any goes, never more than past the far edge (where every
    // lookup lands on the edge's own texel).
    const int far = int(std::ceil(std::min(std::max(reach, inward) * h, float(w + h)))) + 2;
    for (int i = 0; i < 32; ++i) {
        const float a = float(i) * 6.28318530718f / 32.0f, c = std::cos(a), s = std::sin(a);
        for (const bool outward : {true, false}) {
            const float distance = (outward ? reach : inward) * h;
            if (distance <= 0)
                continue;
            for (const float part : {1.0f, 0.5f}) {
                const float x = std::clamp(c * distance * part, float(-far + 1), float(far - 1));
                const float y = std::clamp(s * distance * part, float(-far + 1), float(far - 1));
                lookups.push_back({int(std::floor(x)), int(std::floor(y)), x - std::floor(x), y - std::floor(y), outward});
            }
        }
    }
    // Alpha alone, with the edge columns repeated on both sides.
    const int span = w + 2 * far + 2;
    std::vector<float> alpha(size_t(span) * h);
    constexpr int kTile = 32;
    const int across = (w + kTile - 1) / kTile, down = (h + kTile - 1) / kTile;
    std::vector<float> low(size_t(across) * down, 2.0f), high(size_t(across) * down, -1.0f);
    parallelFor(down, qint64(w) * h, [&](int first, int last) {
        for (int ty = first; ty < last; ++ty)
            for (int y = ty * kTile; y < std::min(h, (ty + 1) * kTile); ++y) {
                const float *from = in + size_t(y) * w * 4;
                float *row = alpha.data() + size_t(y) * span + far;
                for (int x = 0; x < w; ++x)
                    row[x] = from[x * 4 + 3];
                std::fill(row - far, row, row[0]);
                std::fill(row + w, row + w + far + 2, row[w - 1]);
                for (int x = 0; x < w; ++x) {
                    float &l = low[size_t(ty) * across + x / kTile], &m = high[size_t(ty) * across + x / kTile];
                    l = std::min(l, row[x]);
                    m = std::max(m, row[x]);
                }
            }
    });
    const int around = (far + kTile - 1) / kTile;
    parallelFor(down, qint64(w) * h * 4, [&](int first, int last) {
        float most[kTile], least[kTile];
        for (int ty = first; ty < last; ++ty)
            for (int tx = 0; tx < across; ++tx) {
                const int x0 = tx * kTile, n = std::min(w, x0 + kTile) - x0;
                float l = 2.0f, m = -1.0f;
                for (int j = std::max(0, ty - around); j <= std::min(down - 1, ty + around) && l >= m; ++j)
                    for (int i = std::max(0, tx - around); i <= std::min(across - 1, tx + around); ++i) {
                        l = std::min(l, low[size_t(j) * across + i]);
                        m = std::max(m, high[size_t(j) * across + i]);
                    }
                const bool flat = l == m;
                for (int y = ty * kTile; y < std::min(h, (ty + 1) * kTile); ++y) {
                    const float *here = in + (size_t(y) * w + x0) * 4;
                    float *to = out + (size_t(y) * w + x0) * 4;
                    if (flat) {
                        std::copy(here, here + size_t(n) * 4, to);
                        continue;
                    }
                    for (int x = 0; x < n; ++x)
                        most[x] = least[x] = here[x * 4 + 3];
                    for (const Lookup &at : lookups) {
                        const float *top = alpha.data() + size_t(std::clamp(y + at.dy, 0, h - 1)) * span + far + x0 + at.dx;
                        const float *bottom = alpha.data() + size_t(std::clamp(y + at.dy + 1, 0, h - 1)) * span + far + x0 + at.dx;
                        if (at.out)
                            strokeMost(top, bottom, at.fx, at.fy, most, n);
                        else
                            strokeLeast(top, bottom, at.fx, at.fy, least, n);
                    }
                    for (int x = 0; x < n; ++x) {
                        const float ring = std::clamp(most[x] - least[x], 0.0f, 1.0f) * opacity;
                        const float *px = here + x * 4;
                        const float line[4] = {pass.p[4] * ring, pass.p[5] * ring, pass.p[6] * ring, ring};
                        for (int k = 0; k < 4; ++k)
                            to[x * 4 + k] = position < 0.5f ? px[k] + line[k] * (1.0f - px[3]) : line[k] + px[k] * (1.0f - ring);
                    }
                }
            }
    });
}

}

namespace {

// The kinds that read the picture at the same places beside every pixel, a
// run of pixels at a time (taprows.h). What each does is the shader's; the
// two differ by rounding alone.
struct Rows {
    using Span = taprows::Span;
    using vec2 = glslmath::vec2;
    using vec4 = glslmath::vec4;
    const glslmath::modernfx_cpu::Shader &shader;
    const int kind;
    const taprows::Picture &in;
    const int w, h;

    static bool handles(const glslmath::modernfx_cpu::Shader &shader, int kind)
    {
        const vec4 &a = shader.p[0];
        switch (kind) {
        case BokehBlur:
            return a.x >= 0.0001f;
        case ChannelBlur: // in RGB; HSV and YUV take each lookup apart
            return shader.p[1].x < 0.5f && std::max({a.x, a.y, a.z, a.w}) >= 0.0001f;
        case EchoGlow:
        case EdgeGlow:
        case Glint:
        case WonderGlow:
        case BevelAlpha:
        case BevelEmboss:
        case LongShadow:
        case Sharpen:
            return true;
        default:
            return false;
        }
    }

    // Lookup i of a disk's spiral, out to 1.
    static vec2 spiral(int i)
    {
        const float a = float(i) * 2.39996323f;
        return vec2(std::cos(a), std::sin(a));
    }

    // sum += mfGlowAt() around (dx, dy) units from the pixels, times `weight`.
    void glowAt(int x, int y, int n, float dx, float dy, float r, float threshold, float weight, Span &sum) const
    {
        Span s;
        in.tap(x, y, n, dx * h, dy * h, s);
        taprows::addBright(sum, s, threshold, weight / 17, n);
        for (int i = 0; i < 16; ++i) {
            const float rr = std::sqrt((float(i) + 0.5f) / 16) * r;
            const vec2 at = spiral(i);
            in.tap(x, y, n, (dx + at.x * rr) * h, (dy + at.y * rr) * h, s);
            taprows::addBright(sum, s, threshold, weight / 17, n);
        }
    }

    // sum += mfAlphaAt() (dx, dy) units from the pixels, times `weight`.
    void alphaAt(int x, int y, int n, float dx, float dy, float r, float weight, float *sum) const
    {
        Span s;
        for (int i = -1; i < 8; ++i) {
            const float a = float(i) * 6.28318530718f / 8;
            in.tap(x, y, n, (i < 0 ? dx : dx + std::cos(a) * r) * h, (i < 0 ? dy : dy + std::sin(a) * r) * h, s, taprows::Alpha);
            for (int k = 0; k < n; ++k)
                sum[k] += s.c[3][k] * (weight / 9);
        }
    }

    void span(int x, int y, int n, Span &out) const
    {
        const vec4 *p = shader.p;
        Span here, s, light;
        in.tap(x, y, n, 0, 0, here);
        const auto pixel = [&](const Span &from, int i) { return vec4(from.c[0][i], from.c[1][i], from.c[2][i], from.c[3][i]); };
        const auto put = [&](int i, vec4 c) {
            out.c[0][i] = c.x;
            out.c[1][i] = c.y;
            out.c[2][i] = c.z;
            out.c[3][i] = c.w;
        };
        switch (kind) {
        case BokehBlur: {
            const float r = p[0].x, sides = p[0].y, turned = p[0].z, boost = p[0].w, threshold = std::min(p[1].y, 0.998f);
            float total[taprows::kSpan] = {};
            taprows::clear(out, n);
            if (p[1].x > 0.5f) {
                for (int j = 0; j < 8; ++j)
                    for (int i = 0; i < 8; ++i) {
                        const vec2 g((i + 0.5f) / 8, (j + 0.5f) / 8);
                        const float weight = shader.mfLuma(shader.mfRgb(shader.src1(g)));
                        if (weight == 0)
                            continue;
                        in.tap(x, y, n, (g.x - 0.5f) * 2 * r * h, (g.y - 0.5f) * 2 * r * h, s);
                        taprows::addBokeh(out, total, s, weight, boost, threshold, n);
                    }
            } else {
                for (int i = 0; i < 48; ++i) {
                    const float rr = std::sqrt((float(i) + 0.5f) / 48) * r * shader.mfPolygon(float(i) * 2.39996323f - turned, sides);
                    const vec2 at = spiral(i);
                    in.tap(x, y, n, at.x * rr * h, at.y * rr * h, s);
                    taprows::addBokeh(out, total, s, 1, boost, threshold, n);
                }
            }
            for (int i = 0; i < n; ++i)
                put(i, total[i] > 0.0001f ? pixel(out, i) / total[i] : pixel(here, i));
            return;
        }
        case ChannelBlur: {
            const float radius[4] = {p[0].x, p[0].y, p[0].z, p[0].w};
            const float widest = std::max({radius[0], radius[1], radius[2], radius[3]});
            float total[4] = {1, 1, 1, 1};
            out = here;
            for (int i = 1; i < 33; ++i) {
                const float rr = std::sqrt((float(i) - 0.5f) / 32) * widest;
                const vec2 at = spiral(i);
                float weight[4];
                for (int ch = 0; ch < 4; ++ch) {
                    weight[ch] = radius[ch] > 0.0001f ? std::exp(-2 * rr * rr / (radius[ch] * radius[ch])) : 0.0f;
                    total[ch] += weight[ch];
                }
                in.tap(x, y, n, at.x * rr * h, at.y * rr * h, s);
                taprows::add(out, s, weight, n);
            }
            for (int ch = 0; ch < 4; ++ch)
                for (int i = 0; i < n; ++i)
                    out.c[ch][i] /= total[ch];
            return;
        }
        case EchoGlow: {
            taprows::clear(light, n);
            float weight = 1;
            for (int k = 0; k < 6 && float(k) <= p[0].w; ++k) {
                glowAt(x, y, n, -std::cos(p[1].x) * p[1].y * k, -std::sin(p[1].x) * p[1].y * k, p[0].y * (1 + k * 0.3f), p[0].x, weight, light);
                weight *= p[1].z;
            }
            const float tint[3] = {(1 + (p[2].x - 1) * p[2].w) * p[0].z, (1 + (p[2].y - 1) * p[2].w) * p[0].z, (1 + (p[2].z - 1) * p[2].w) * p[0].z};
            taprows::addLight(here, light, tint, out, n);
            return;
        }
        case EdgeGlow: {
            Span right, up, down;
            float *edges = light.c[0];
            std::fill(edges, edges + n, 0.0f);
            const bool alpha = p[0].w > 0.5f;
            const int channels = alpha ? taprows::Alpha : taprows::All;
            for (int i = 0; i < 16; ++i) {
                const float rr = std::sqrt((float(i) + 0.5f) / 16) * p[0].y * h;
                const vec2 at = spiral(i);
                const float dx = at.x * rr, dy = at.y * rr;
                in.tap(x, y, n, dx - 1.5f, dy, s, channels);
                in.tap(x, y, n, dx + 1.5f, dy, right, channels);
                in.tap(x, y, n, dx, dy - 1.5f, up, channels);
                in.tap(x, y, n, dx, dy + 1.5f, down, channels);
                taprows::addEdges(edges, s, right, up, down, alpha, p[0].x, n);
            }
            std::copy(edges, edges + n, light.c[1]);
            std::copy(edges, edges + n, light.c[2]);
            const float k = p[0].z * 4 / 16, tint[3] = {p[1].x * k, p[1].y * k, p[1].z * k};
            taprows::addLight(here, light, tint, out, n);
            return;
        }
        case Glint: {
            const float threshold = p[0].x, rays = std::clamp(p[0].w, 2.0f, 8.0f);
            taprows::clear(light, n);
            for (int k = 0; k < 8 && float(k) < rays; ++k) {
                const float a = p[1].x + float(k) * 3.14159265359f / rays;
                const float dx = std::cos(a) * p[0].y * h, dy = std::sin(a) * p[0].y * h;
                for (int i = -8; i <= 8; ++i) {
                    if (i == 0)
                        continue;
                    const float f = float(i) / 8, weight = (1 - std::abs(f)) * (1 - std::abs(f));
                    if (weight == 0)
                        continue;
                    in.tap(x, y, n, dx * f, dy * f, s);
                    taprows::addBright(light, s, threshold, weight, n);
                }
            }
            const float k = p[0].z / rays, tint[3] = {p[2].x * k, p[2].y * k, p[2].z * k};
            taprows::addLight(here, light, tint, out, n);
            return;
        }
        case WonderGlow: {
            taprows::clear(light, n);
            glowAt(x, y, n, 0, 0, p[0].y, p[0].x, 0.6f, light);
            glowAt(x, y, n, 0, 0, p[0].y * 0.3f, p[0].x, 0.8f, light);
            for (int i = 0; i < n; ++i) {
                const float l = light.c[0][i] * 0.2126f + light.c[1][i] * 0.7152f + light.c[2][i] * 0.0722f;
                for (int ch = 0; ch < 3; ++ch)
                    light.c[ch][i] = std::max(l + (light.c[ch][i] - l) * p[0].w, 0.0f);
            }
            const float k = p[0].z * 1.5f;
            const float tint[3] = {(1 + (p[1].x - 1) * p[1].w) * k, (1 + (p[1].y - 1) * p[1].w) * k, (1 + (p[1].z - 1) * p[1].w) * k};
            taprows::addLight(here, light, tint, out, n);
            return;
        }
        case BevelAlpha:
        case BevelEmboss: {
            const float size = std::max(p[0].x, shader.info.w);
            const float soft = kind == BevelEmboss ? std::max(p[0].w, shader.info.w) : size * 0.5f;
            float gx[taprows::kSpan] = {}, gy[taprows::kSpan] = {};
            alphaAt(x, y, n, size, 0, soft, 1, gx);
            alphaAt(x, y, n, -size, 0, soft, -1, gx);
            alphaAt(x, y, n, 0, size, soft, 1, gy);
            alphaAt(x, y, n, 0, -size, soft, -1, gy);
            for (int i = 0; i < n; ++i)
                put(i, shader.mfBevel(kind, pixel(here, i), gx[i], gy[i]));
            return;
        }
        case Sharpen: {
            const float r = std::max(p[0].y, shader.info.w) * h;
            taprows::clear(light, n);
            for (int i = 0; i < 8; ++i) {
                const float a = float(i) * 6.28318530718f / 8;
                in.tap(x, y, n, std::cos(a) * r, std::sin(a) * r, s);
                taprows::add(light, s, 1.0f / 8, n);
            }
            for (int i = 0; i < n; ++i)
                put(i, shader.mfSharpened(pixel(here, i), pixel(light, i)));
            return;
        }
        default: { // LongShadow
            float *shadow = light.c[3];
            std::fill(shadow, shadow + n, 0.0f);
            const float dx = std::cos(p[0].x) * p[0].y * h, dy = std::sin(p[0].x) * p[0].y * h;
            for (int i = 1; i <= 40; ++i) {
                const float f = float(i) / 40;
                in.tap(x, y, n, -dx * f, -dy * f, s, taprows::Alpha);
                taprows::most(shadow, s.c[3], 1 - f * p[0].w, n);
            }
            for (int i = 0; i < n; ++i) {
                const float a = shadow[i] * p[0].z;
                put(i, shader.mfOver(pixel(here, i), vec4(p[1].x * a, p[1].y * a, p[1].z * a, a)));
            }
            return;
        }
        }
    }
};

A1_PIXEL_MATH_BEGIN
// Radial and Zoom Blur's `amount` for n pixels, uy and ux0 onward from the
// center (in rows of the picture): none inside `from`, all past `wide` more.
A1_WIDE_LOOP bool sweepAmounts(float ux0, float uy, float unit, float from, float wide, float amount, float *__restrict out, int n)
{
    int any = 0;
    for (int i = 0; i < n; ++i) {
        const float ux = (ux0 + float(i)) * unit;
        float t = (A1_SQRT(ux * ux + uy * uy * unit * unit) - from) / wide;
        t = t < 0 ? 0.0f : t;
        t = t > 1 ? 1.0f : t;
        out[i] = amount * (t * t * (3 - 2 * t));
        any |= out[i] > 1e-5f || out[i] < -1e-5f;
    }
    return any != 0;
}
A1_WIDE_LOOP void placesAlong(float x0, float y0, const float *__restrict dx, const float *__restrict dy, float by, float *__restrict x, float *__restrict y, int n)
{
    for (int i = 0; i < n; ++i) {
        x[i] = x0 + float(i) + dx[i] * by;
        y[i] = y0 + dy[i] * by;
    }
}
// Every pixel's place on its arc, and that place turned on by one step.
A1_WIDE_LOOP void turnOn(float ox, float oy, float *__restrict dx, float *__restrict dy, const float *__restrict c, const float *__restrict s,
                         float *__restrict x, float *__restrict y, int n)
{
    for (int i = 0; i < n; ++i) {
        const float px = dx[i], py = dy[i];
        x[i] = ox + px;
        y[i] = oy + py;
        dx[i] = c[i] * px - s[i] * py;
        dy[i] = s[i] * px + c[i] * py;
    }
}
A1_PIXEL_MATH_END

// The kinds whose lookups turn, stretch or grow from pixel to pixel, a run
// of pixels at a time (taprows::Texels), from a picture of 8 bits.
struct Scattered {
    using Span = taprows::Span;
    using vec2 = glslmath::vec2;
    using vec3 = glslmath::vec3;
    using vec4 = glslmath::vec4;
    const glslmath::modernfx_cpu::Shader &shader;
    const int kind;
    const taprows::Texels &in;
    const int w, h;

    static bool handles(int kind)
    {
        return kind == CompoundBlur || kind == FocusBlur || kind == RadialBlur || kind == ZoomBlur || kind == VolumetricRays || kind == Emboss;
    }

    // mfDisk() with a radius for each pixel, in units; none: the pixel.
    void disks(int x0, int y0, int n, const float *radius, const Span &here, Span &out) const
    {
        float reach[taprows::kSpan], x[taprows::kSpan], y[taprows::kSpan];
        bool any = false;
        for (int i = 0; i < n; ++i) {
            reach[i] = radius[i] > 0.0001f ? radius[i] * h : 0.0f;
            any = any || reach[i] > 0;
        }
        out = here;
        if (!any)
            return;
        Span s;
        for (int i = 0; i < 32; ++i) {
            const float rr = std::sqrt((float(i) + 0.5f) / 32.0f);
            const vec2 at = Rows::spiral(i);
            const float sx = at.x * rr, sy = at.y * rr;
            for (int k = 0; k < n; ++k) {
                x[k] = float(x0 + k) + reach[k] * sx;
                y[k] = float(y0) + reach[k] * sy;
            }
            in.at(x, y, n, s);
            taprows::add(out, s, 1, n);
        }
        taprows::scale(out, 1 / 33.0f, n);
        for (int i = 0; i < n; ++i)
            if (reach[i] == 0)
                for (int ch = 0; ch < 4; ++ch)
                    out.c[ch][i] = here.c[ch][i];
    }

    void span(int x0, int y0, int n, Span &out) const
    {
        const vec4 *p = shader.p;
        float x[taprows::kSpan], y[taprows::kSpan], dx[taprows::kSpan], dy[taprows::kSpan], amount[taprows::kSpan];
        Span here, s;
        for (int i = 0; i < n; ++i) {
            x[i] = float(x0 + i);
            y[i] = float(y0);
        }
        in.at(x, y, n, here);
        const auto uv = [&](int i) { return vec2((float(x0 + i) + 0.5f) / w, (float(y0) + 0.5f) / h); };
        const auto pixel = [&](int i) { return vec4(here.c[0][i], here.c[1][i], here.c[2][i], here.c[3][i]); };
        if (kind == CompoundBlur) {
            for (int i = 0; i < n; ++i) {
                const float l = shader.mfLuma(shader.mfRgb(p[0].z > 0.5f ? pixel(i) : shader.src1(uv(i))));
                amount[i] = p[0].x * (p[0].y > 0.5f ? 1 - l : l);
            }
            return disks(x0, y0, n, amount, here, out);
        }
        if (kind == FocusBlur) {
            const float hw = std::max(p[0].z, 0.0001f), hh = std::max(p[0].w, 0.0001f), mode = p[1].z;
            const float c = std::cos(-p[1].w), t = std::sin(-p[1].w), wide = std::max(p[1].y, 0.0001f);
            for (int i = 0; i < n; ++i) {
                const vec2 v = shader.mfUnits(uv(i), vec2(p[0].x, p[0].y)), u(c * v.x - t * v.y, t * v.x + c * v.y);
                const float d = mode < 0.5f   ? std::max(std::abs(u.x) - hw, std::abs(u.y) - hh)
                                : mode < 1.5f ? (std::sqrt(u.x * u.x / (hw * hw) + u.y * u.y / (hh * hh)) - 1) * std::min(hw, hh)
                                              : std::abs(u.y) - hh;
                amount[i] = p[1].x * glslmath::smoothstep(0, wide, d);
            }
            return disks(x0, y0, n, amount, here, out);
        }
        if (kind == Emboss) {
            // The brightness on four sides, then the picture moved by its slope.
            const float r = std::max(p[0].z, shader.info.w) * h, cx = std::cos(p[0].y) * r, cy = std::sin(p[0].y) * r;
            const float offX[4] = {cx, -cx, -cy, cy}, offY[4] = {cy, -cy, cx, -cx};
            float side[4][taprows::kSpan];
            for (int k = 0; k < 4; ++k) {
                for (int i = 0; i < n; ++i) {
                    x[i] = float(x0 + i) + offX[k];
                    y[i] = float(y0) + offY[k];
                }
                in.at(x, y, n, s);
                taprows::straighten(s, n);
                for (int i = 0; i < n; ++i)
                    side[k][i] = 0.2126f * s.c[0][i] + 0.7152f * s.c[1][i] + 0.0722f * s.c[2][i];
            }
            const float bend = p[0].w * 0.05f * h;
            for (int i = 0; i < n; ++i) {
                x[i] = float(x0 + i) + (side[0][i] - side[1][i]) * bend;
                y[i] = float(y0) + (side[2][i] - side[3][i]) * bend;
            }
            in.at(x, y, n, s);
            const vec3 tint = shader.mfRgb(p[2]) * 2.0f;
            for (int i = 0; i < n; ++i) {
                const vec3 grey(std::clamp(0.5f + (side[0][i] - side[1][i]) * p[0].x, 0.0f, 1.0f));
                const vec4 base(s.c[0][i], s.c[1][i], s.c[2][i], s.c[3][i]);
                const vec4 c = shader.mfPremul(shader.mfBlend(p[1].x, shader.mfStraight(base), glslmath::mix(grey, grey * tint, p[1].y)),
                                               std::max(base.w, here.c[3][i]));
                out.c[0][i] = c.x;
                out.c[1][i] = c.y;
                out.c[2][i] = c.z;
                out.c[3][i] = c.w;
            }
            return;
        }
        const float px = float(x0), py = float(y0);
        if (kind == VolumetricRays) {
            for (int i = 0; i < n; ++i) {
                dx[i] = (p[0].x * w - 0.5f - (px + float(i))) * p[0].z;
                dy[i] = (p[0].y * h - 0.5f - py) * p[0].z;
            }
            Span light;
            taprows::clear(light, n);
            float total = 0;
            for (int i = 0; i < 32; ++i) {
                const float t = float(i) / 31, weight = 1 - t * p[1].y;
                total += weight;
                placesAlong(px, py, dx, dy, t, x, y, n);
                in.at(x, y, n, s);
                taprows::addBright(light, s, p[1].x, weight, n);
            }
            const float k = p[0].w * 2 / std::max(total, 0.001f), tint[3] = {p[2].x * k, p[2].y * k, p[2].z * k};
            taprows::addLight(here, light, tint, out, n);
            return;
        }
        // Radial Blur (spin) and Zoom Blur.
        const float ox = p[0].x * w - 0.5f, oy = p[0].y * h - 0.5f, uy = py - oy;
        out = here;
        if (!sweepAmounts(px - ox, uy, 1.0f / h, p[0].w, std::max(p[1].x, 0.0001f), p[0].z, amount, n))
            return;
        if (kind == RadialBlur && p[1].y >= 2) {
            // Every other slice turns the other way. Along a row the angle
            // only grows or only falls: two places in one slice have
            // nothing else between them.
            const auto turned = [&](int i) {
                return std::floor(glslmath::fract(std::atan2(uy, px + float(i) - ox) / 6.28318530718f + 1) * p[1].y);
            };
            constexpr int run = 32;
            for (int from = 0; from < n; from += run) {
                const int to = std::min(from + run, n);
                const float first = turned(from), last = turned(to - 1);
                for (int i = from; i < to; ++i) {
                    const float slice = first == last ? first : turned(i);
                    amount[i] = glslmath::mod(slice, 2.0f) >= 0.5f ? -amount[i] : amount[i];
                }
            }
        }
        taprows::clear(out, n);
        if (kind == ZoomBlur) {
            for (int i = 0; i < n; ++i) {
                dx[i] = (px + float(i) - ox) * amount[i];
                dy[i] = uy * amount[i];
            }
            const float dir = p[1].z;
            for (int i = 0; i < 32; ++i) {
                const float t = float(i) / 31, k = dir < 0.5f ? t - 0.5f : dir < 1.5f ? -t : t;
                placesAlong(px, py, dx, dy, k, x, y, n);
                in.at(x, y, n, s);
                taprows::add(out, s, 1, n);
            }
        } else {
            // From one end of the arc to the other in 31 equal turns.
            float c[taprows::kSpan], t[taprows::kSpan], startC[taprows::kSpan], startS[taprows::kSpan];
            for (int i = 0; i < n; ++i)
                t[i] = amount[i] * -0.5f;
            taprows::turns(t, startC, startS, n);
            for (int i = 0; i < n; ++i) {
                const float ux = px + float(i) - ox;
                dx[i] = startC[i] * ux - startS[i] * uy;
                dy[i] = startS[i] * ux + startC[i] * uy;
                x[i] = amount[i] / 31;
            }
            taprows::turns(x, c, t, n);
            for (int i = 0; i < 32; ++i) {
                turnOn(ox, oy, dx, dy, c, t, x, y, n);
                in.at(x, y, n, s);
                taprows::add(out, s, 1, n);
            }
        }
        taprows::scale(out, 1.0f / 32, n);
        for (int i = 0; i < n; ++i)
            if (std::abs(amount[i]) < 0.00001f)
                for (int ch = 0; ch < 4; ++ch)
                    out.c[ch][i] = here.c[ch][i];
    }
};

// Light Leaks a row at a time: the noise for a run of pixels at once.
void lightLeaks(const glslmath::modernfx_cpu::Shader &shader, int w, int h, int y, float *out)
{
    using namespace glslmath;
    const vec4 *p = shader.p;
    const float time = p[0].z, seed = p[0].w * 5.3f, scale = std::max(p[0].y, 0.05f);
    const vec2 from[2] = {vec2(seed + time * 0.15f, seed * 0.7f - time * 0.05f), vec2(time * -0.11f, -seed)};
    const float by[2] = {scale * 1.3f, scale * 2.1f};
    for (int x0 = 0; x0 < w; x0 += taprows::kSpan) {
        const int n = std::min(taprows::kSpan, w - x0);
        const float v = (y + 0.5f) / h;
        float f[2][taprows::kSpan], x[taprows::kSpan], z[taprows::kSpan], one[taprows::kSpan];
        for (int k = 0; k < 2; ++k) {
            for (int i = 0; i < n; ++i) {
                const vec2 u = shader.mfUnits(vec2((x0 + i + 0.5f) / w, v), vec2(0.5f)) * by[k] + from[k];
                x[i] = u.x;
                z[i] = u.y;
                f[k][i] = 0;
            }
            float amp = 0.5f;
            for (int o = 0; o < 4; ++o) {
                taprows::noise(x, z, n, one);
                for (int i = 0; i < n; ++i) {
                    f[k][i] += amp * one[i];
                    x[i] = x[i] * 2.03f + 17.1f;
                    z[i] = z[i] * 2.03f + 9.7f;
                }
                amp *= 0.5f;
            }
        }
        for (int i = 0; i < n; ++i) {
            const size_t at = (size_t(y) * w + x0 + i) * 4;
            const float *px = shader.s0.px + at;
            const float leak = smoothstep(0.35f, 0.85f, f[0][i]) * (0.4f + f[1][i]);
            const vec3 tint = mix(shader.mfRgb(p[1]), shader.mfRgb(p[2]), f[1][i]);
            float flare = 0;
            if (p[3].x != 0) {
                const vec2 fu = shader.mfUnits(vec2((x0 + i + 0.5f) / w, v), vec2(p[3].y, p[3].z));
                flare = std::exp(-dot(fu, fu) * 3) * p[3].x;
            }
            const vec4 c = shader.mfAddLight(vec4(px[0], px[1], px[2], px[3]), tint * (leak * p[0].x * 1.5f + flare));
            std::memcpy(out + at, &c, sizeof c);
        }
    }
}

// Rows first .. last - 1 of a shader kind, a pixel at a time.
A1_WIDE_CALLS void shaderRows(const glslmath::modernfx_cpu::Shader &shader, int kind, int w, int h, int first, int last, float *out)
{
    for (int y = first; y < last; ++y)
        for (int x = 0; x < w; ++x) {
            const glslmath::vec4 c = shader.modernFx(kind, glslmath::vec2((x + 0.5f) / w, (y + 0.5f) / h));
            float *o = out + (size_t(y) * w + x) * 4;
            o[0] = c.x;
            o[1] = c.y;
            o[2] = c.z;
            o[3] = c.w;
        }
}

}

namespace {

glslmath::modernfx_cpu::Shader shaderFor(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay)
{
    using namespace glslmath;
    modernfx_cpu::Shader shader;
    shader.info = vec4(float(pass.kind), float(w) / std::max(1, h), 1.0f / std::max(1, w), 1.0f / std::max(1, h));
    for (int i = 0; i < 24; ++i)
        shader.p[i] = vec4(pass.p[i * 4], pass.p[i * 4 + 1], pass.p[i * 4 + 2], pass.p[i * 4 + 3]);
    shader.s0 = Sampler{in, w, h};
    shader.s1 = Sampler{overlay, w, h};
    shader.hasS1 = overlay != nullptr;
    return shader;
}

// Every run of pixels of the picture by `spans`, given to put(span, x, y, n).
template <typename Spans, typename Put>
void bySpans(const Spans &spans, int w, int h, Put &&put)
{
    parallelFor(h, qint64(w) * h * 16, [&](int first, int last) {
        taprows::Span span;
        // Down each run of columns in turn: the rows a run looks up are
        // then still at hand for the next row down.
        for (int x = 0; x < w; x += taprows::kSpan) {
            const int n = std::min(taprows::kSpan, w - x);
            for (int y = first; y < last; ++y) {
                spans.span(x, y, n, span);
                put(span, x, y, n);
            }
        }
    });
}

// Does the kinds Rows and Scattered do; false for the rest.
template <typename Put>
bool spanned(const glslmath::modernfx_cpu::Shader &shader, int kind, const float *in, const Bytes &bytes, int w, int h, Put &&put)
{
    if (Rows::handles(shader, kind)) {
        const taprows::Picture picture = bytes.bits ? taprows::Picture::fromBytes(bytes.bits, bytes.stride, w, h, bytes.r, bytes.g, bytes.b, bytes.a)
                                                    : taprows::Picture::fromFloats(in, w, h);
        bySpans(Rows{shader, kind, picture, w, h}, w, h, put);
        return true;
    }
    if (bytes.bits && Scattered::handles(kind)) {
        const taprows::Texels texels = taprows::Texels::fromBytes(bytes.bits, bytes.stride, w, h, bytes.r, bytes.g, bytes.b, bytes.a);
        bySpans(Scattered{shader, kind, texels, w, h}, w, h, put);
        return true;
    }
    return false;
}

}

bool runBytes(const layerfx::Pass &pass, const Bytes &bytes, int w, int h, const float *overlay, uchar *out, qsizetype outStride)
{
    return bytes.bits && spanned(shaderFor(pass, nullptr, w, h, overlay), pass.kind, nullptr, bytes, w, h, [&](const taprows::Span &span, int x, int y, int n) {
        taprows::toBytes(span, out + y * outStride + x * 4, bytes.r, bytes.g, bytes.b, bytes.a, n);
    });
}

void run(const layerfx::Pass &pass, const float *in, int w, int h, const float *overlay, float *out, bool plain, const Bytes &bytes)
{
    if (pass.kind == Stroke && !plain)
        return stroke(pass, in, w, h, out);
    glslmath::modernfx_cpu::Shader shader = shaderFor(pass, in, w, h, overlay);
    shader.plain = plain;
    const int kind = pass.kind;
    if (!plain && spanned(shader, kind, in, bytes, w, h, [&](const taprows::Span &span, int x, int y, int n) {
            taprows::interleave(span, out + (size_t(y) * w + x) * 4, n);
        }))
        return;
    if (!plain && kind == LightLeaks) {
        parallelFor(h, qint64(w) * h * 16, [&](int first, int last) {
            for (int y = first; y < last; ++y)
                lightLeaks(shader, w, h, y, out);
        });
        return;
    }
    parallelFor(h, qint64(w) * h * 16, [&](int first, int last) { shaderRows(shader, kind, w, h, first, last, out); });
}

}

#include "transitions.h"
#include "parallel.h"
#include <QFileInfo>

#include <QRandomGenerator>

#include "compositor.h"
#include "imageload.h"
#include "timelinestate.h"

#include <QCoreApplication>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QtConcurrent/QtConcurrentMap>
#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>

namespace transitions {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

// Kinds, as the shader numbers them. 1-23 uncover the incoming clip with a
// shape; 30-37 move the pictures; 40-42 mix them; 50-57 are for 360 video.
enum Kind {
    Wipe = 1, BarnDoors, IrisRound, IrisBox, ClockWipe, IrisCross, IrisDiamond, BandWipe, CheckerWipe, CheckerBoard,
    GradientWipe, Inset, PaintSplatter, Pinwheel, RadialWipe, RandomBlocks, RandomWipe, SpiralBoxes, VenetianBlinds,
    WedgeWipe, ZigZagBlocks, PagePeel, PageTurn,
    Push = 30, Slide, BandSlide, Split, CenterSplit, Whip, CubeSpin, FlipOver,
    NonAdditive = 40, Additive, Film, FocusDissolve,
    VrIris = 50, VrGradient, VrBlocks, VrChromaLeaks, VrLightLeaks, VrLightRays, VrMobius, VrBlur,
    // The modern ones (transition_modern.glsl).
    BlurDissolve = 60, DipToColor, LumaFade, BurnAlpha, MosaicT,
    DirectionalBlurT = 70, RadialBlurT, ZoomBlurT, CrossZoomT, Flash, GlowT, LensBlurT, LightSweep, Phosphor, SolarizeT,
    Stripe, Ray, Flare, ChromaLeaks, LightLeak, BurnChroma,
    Chaos = 90, Earthquake, FlickerT, Glass, Glitch, Grunge, Kaleidoscope, Liquid, TvPower, VhsDamage,
    BlockMotion = 100, FlipMotion, FoldMotion, PopMotion, PullMotion, SpinMotion, SpringMotion, TravelMotion,
    Roll3D = 110, FilmRoll, RollT, PushM, SlideM, SplitM, Stretch, WhipM, Spin3D, Spinback3D, FrameT, Louver, MirrorT,
    SliceT = 124, WaveT,
    LinearWipeM = 131, NeonWipe, PanelWipe, PlateauWipe, RadialWipeM, SoftWipe, StarWipe, StretchWipe, ShapeDissolve,
    MotionCamera, MotionTween, ShapeFlow
};

bool moves(int kind) { return (kind >= Push && kind <= FlipOver) || kind == PagePeel || kind == PageTurn; }

}

const QVector<Info> &all()
{
    static const QVector<Info> list{
        {"cubeSpin", QT_TRANSLATE_NOOP("Effects", "Cube Spin"), "Video Transitions/3D Motion", CubeSpin},
        {"flipOver", QT_TRANSLATE_NOOP("Effects", "Flip Over"), "Video Transitions/3D Motion", FlipOver},
        {"additive", QT_TRANSLATE_NOOP("Effects", "Additive Dissolve"), "Video Transitions/Dissolve", Additive},
        {"dissolve", QT_TRANSLATE_NOOP("Effects", "Cross Dissolve"), "Video Transitions/Dissolve", 0},
        {"dipBlack", QT_TRANSLATE_NOOP("Effects", "Dip to Black"), "Video Transitions/Dissolve", 0},
        {"dipWhite", QT_TRANSLATE_NOOP("Effects", "Dip to White"), "Video Transitions/Dissolve", 0},
        {"film", QT_TRANSLATE_NOOP("Effects", "Film Dissolve"), "Video Transitions/Dissolve", Film},
        {"morphCut", QT_TRANSLATE_NOOP("Effects", "Morph Cut"), "Video Transitions/Dissolve", 0},
        {"nonAdditive", QT_TRANSLATE_NOOP("Effects", "Non-Additive Dissolve"), "Video Transitions/Dissolve", NonAdditive},
        {"vrChromaLeaks", QT_TRANSLATE_NOOP("Effects", "VR Chroma Leaks"), "Video Transitions/Immersive Video", VrChromaLeaks},
        {"vrGradientWipe", QT_TRANSLATE_NOOP("Effects", "VR Gradient Wipe"), "Video Transitions/Immersive Video", VrGradient},
        {"vrIrisWipe", QT_TRANSLATE_NOOP("Effects", "VR Iris Wipe"), "Video Transitions/Immersive Video", VrIris},
        {"vrLightLeaks", QT_TRANSLATE_NOOP("Effects", "VR Light Leaks"), "Video Transitions/Immersive Video", VrLightLeaks},
        {"vrLightRays", QT_TRANSLATE_NOOP("Effects", "VR Light Rays"), "Video Transitions/Immersive Video", VrLightRays},
        {"vrMobiusZoom", QT_TRANSLATE_NOOP("Effects", "VR Mobius Zoom"), "Video Transitions/Immersive Video", VrMobius},
        {"vrRandomBlocks", QT_TRANSLATE_NOOP("Effects", "VR Random Blocks"), "Video Transitions/Immersive Video", VrBlocks},
        {"vrSphericalBlur", QT_TRANSLATE_NOOP("Effects", "VR Spherical Blur"), "Video Transitions/Immersive Video", VrBlur},
        {"irisBox", QT_TRANSLATE_NOOP("Effects", "Iris Box"), "Video Transitions/Iris", IrisBox},
        {"irisCross", QT_TRANSLATE_NOOP("Effects", "Iris Cross"), "Video Transitions/Iris", IrisCross},
        {"irisDiamond", QT_TRANSLATE_NOOP("Effects", "Iris Diamond"), "Video Transitions/Iris", IrisDiamond},
        {"irisRound", QT_TRANSLATE_NOOP("Effects", "Iris Round"), "Video Transitions/Iris", IrisRound},
        {"pagePeel", QT_TRANSLATE_NOOP("Effects", "Page Peel"), "Video Transitions/Page Peel", PagePeel},
        {"pageTurn", QT_TRANSLATE_NOOP("Effects", "Page Turn"), "Video Transitions/Obsolete", PageTurn},
        {"bandSlide", QT_TRANSLATE_NOOP("Effects", "Band Slide"), "Video Transitions/Obsolete", BandSlide},
        {"centerSplit", QT_TRANSLATE_NOOP("Effects", "Center Split"), "Video Transitions/Slide", CenterSplit},
        {"push", QT_TRANSLATE_NOOP("Effects", "Push (Legacy)"), "Video Transitions/Legacy", Push},
        {"slide", QT_TRANSLATE_NOOP("Effects", "Slide (Legacy)"), "Video Transitions/Legacy", Slide},
        {"split", QT_TRANSLATE_NOOP("Effects", "Split (Legacy)"), "Video Transitions/Legacy", Split},
        {"whip", QT_TRANSLATE_NOOP("Effects", "Whip (Legacy)"), "Video Transitions/Legacy", Whip},
        {"bandWipe", QT_TRANSLATE_NOOP("Effects", "Band Wipe"), "Video Transitions/Obsolete", BandWipe},
        {"barnDoors", QT_TRANSLATE_NOOP("Effects", "Barn Doors"), "Video Transitions/Wipe", BarnDoors},
        {"checkerWipe", QT_TRANSLATE_NOOP("Effects", "Checker Wipe"), "Video Transitions/Obsolete", CheckerWipe},
        {"checkerBoard", QT_TRANSLATE_NOOP("Effects", "CheckerBoard"), "Video Transitions/Obsolete", CheckerBoard},
        {"clockWipe", QT_TRANSLATE_NOOP("Effects", "Clock Wipe"), "Video Transitions/Wipe", ClockWipe},
        {"gradientWipe", QT_TRANSLATE_NOOP("Effects", "Gradient Wipe"), "Video Transitions/Wipe", GradientWipe},
        {"inset", QT_TRANSLATE_NOOP("Effects", "Inset"), "Video Transitions/Wipe", Inset},
        {"paintSplatter", QT_TRANSLATE_NOOP("Effects", "Paint Splatter"), "Video Transitions/Obsolete", PaintSplatter},
        {"pinwheel", QT_TRANSLATE_NOOP("Effects", "Pinwheel"), "Video Transitions/Obsolete", Pinwheel},
        {"radialWipe", QT_TRANSLATE_NOOP("Effects", "Radial Wipe (Legacy)"), "Video Transitions/Legacy", RadialWipe},
        {"randomBlocks", QT_TRANSLATE_NOOP("Effects", "Random Blocks"), "Video Transitions/Obsolete", RandomBlocks},
        {"randomWipe", QT_TRANSLATE_NOOP("Effects", "Random Wipe"), "Video Transitions/Obsolete", RandomWipe},
        {"spiralBoxes", QT_TRANSLATE_NOOP("Effects", "Spiral Boxes"), "Video Transitions/Obsolete", SpiralBoxes},
        {"venetianBlinds", QT_TRANSLATE_NOOP("Effects", "Venetian Blinds"), "Video Transitions/Obsolete", VenetianBlinds},
        {"wedgeWipe", QT_TRANSLATE_NOOP("Effects", "Wedge Wipe"), "Video Transitions/Obsolete", WedgeWipe},
        {"wipe", QT_TRANSLATE_NOOP("Effects", "Wipe"), "Video Transitions/Wipe", Wipe},
        {"zigZagBlocks", QT_TRANSLATE_NOOP("Effects", "Zig-Zag Blocks"), "Video Transitions/Obsolete", ZigZagBlocks},
        {"crossZoom", QT_TRANSLATE_NOOP("Effects", "Cross Zoom (Legacy)"), "Video Transitions/Legacy", 0},
        // The modern transitions (25.5 to 27.0), drawn by transition_modern.glsl.
        {"blurDissolve", QT_TRANSLATE_NOOP("Effects", "Blur Dissolve"), "Video Transitions/Dissolve", BlurDissolve},
        {"burnAlpha", QT_TRANSLATE_NOOP("Effects", "Burn Alpha"), "Video Transitions/Dissolve", BurnAlpha},
        {"dipToColor", QT_TRANSLATE_NOOP("Effects", "Dip To Color"), "Video Transitions/Dissolve", DipToColor},
        {"lumaFade", QT_TRANSLATE_NOOP("Effects", "Luma Fade"), "Video Transitions/Dissolve", LumaFade},
        {"mosaicTransition", QT_TRANSLATE_NOOP("Effects", "Mosaic"), "Video Transitions/Dissolve", MosaicT},
        {"chaos", QT_TRANSLATE_NOOP("Effects", "Chaos"), "Video Transitions/Grunge & Distort", Chaos},
        {"earthquake", QT_TRANSLATE_NOOP("Effects", "Earthquake"), "Video Transitions/Grunge & Distort", Earthquake},
        {"flickerTransition", QT_TRANSLATE_NOOP("Effects", "Flicker"), "Video Transitions/Grunge & Distort", FlickerT},
        {"glass", QT_TRANSLATE_NOOP("Effects", "Glass"), "Video Transitions/Grunge & Distort", Glass},
        {"glitch", QT_TRANSLATE_NOOP("Effects", "Glitch"), "Video Transitions/Grunge & Distort", Glitch},
        {"grunge", QT_TRANSLATE_NOOP("Effects", "Grunge"), "Video Transitions/Grunge & Distort", Grunge},
        {"kaleidoscope", QT_TRANSLATE_NOOP("Effects", "Kaleidoscope"), "Video Transitions/Grunge & Distort", Kaleidoscope},
        {"liquidDistortion", QT_TRANSLATE_NOOP("Effects", "Liquid Distortion"), "Video Transitions/Grunge & Distort", Liquid},
        {"tvPower", QT_TRANSLATE_NOOP("Effects", "TV Power"), "Video Transitions/Grunge & Distort", TvPower},
        {"vhsDamage", QT_TRANSLATE_NOOP("Effects", "VHS Damage"), "Video Transitions/Grunge & Distort", VhsDamage},
        {"burnChroma", QT_TRANSLATE_NOOP("Effects", "Burn Chroma"), "Video Transitions/Lights & Blurs", BurnChroma},
        {"chromaLeaks", QT_TRANSLATE_NOOP("Effects", "Chroma Leaks"), "Video Transitions/Lights & Blurs", ChromaLeaks},
        {"crossZoomModern", QT_TRANSLATE_NOOP("Effects", "Cross Zoom"), "Video Transitions/Lights & Blurs", CrossZoomT},
        {"directionalBlurTransition", QT_TRANSLATE_NOOP("Effects", "Directional Blur"), "Video Transitions/Lights & Blurs", DirectionalBlurT},
        {"flare", QT_TRANSLATE_NOOP("Effects", "Flare"), "Video Transitions/Lights & Blurs", Flare},
        {"flash", QT_TRANSLATE_NOOP("Effects", "Flash"), "Video Transitions/Lights & Blurs", Flash},
        {"glowTransition", QT_TRANSLATE_NOOP("Effects", "Glow"), "Video Transitions/Lights & Blurs", GlowT},
        {"lensBlurTransition", QT_TRANSLATE_NOOP("Effects", "Lens Blur"), "Video Transitions/Lights & Blurs", LensBlurT},
        {"lightLeak", QT_TRANSLATE_NOOP("Effects", "Light Leak"), "Video Transitions/Lights & Blurs", LightLeak},
        {"lightSweep", QT_TRANSLATE_NOOP("Effects", "Light Sweep"), "Video Transitions/Lights & Blurs", LightSweep},
        {"phosphor", QT_TRANSLATE_NOOP("Effects", "Phosphor"), "Video Transitions/Lights & Blurs", Phosphor},
        {"radialBlurTransition", QT_TRANSLATE_NOOP("Effects", "Radial Blur"), "Video Transitions/Lights & Blurs", RadialBlurT},
        {"ray", QT_TRANSLATE_NOOP("Effects", "Ray"), "Video Transitions/Lights & Blurs", Ray},
        {"solarizeTransition", QT_TRANSLATE_NOOP("Effects", "Solarize"), "Video Transitions/Lights & Blurs", SolarizeT},
        {"stripe", QT_TRANSLATE_NOOP("Effects", "Stripe"), "Video Transitions/Lights & Blurs", Stripe},
        {"zoomBlurTransition", QT_TRANSLATE_NOOP("Effects", "Zoom Blur"), "Video Transitions/Lights & Blurs", ZoomBlurT},
        {"blockMotion", QT_TRANSLATE_NOOP("Effects", "Block Motion"), "Video Transitions/Motion", BlockMotion},
        {"flipMotion", QT_TRANSLATE_NOOP("Effects", "Flip Motion"), "Video Transitions/Motion", FlipMotion},
        {"foldMotion", QT_TRANSLATE_NOOP("Effects", "Fold Motion"), "Video Transitions/Motion", FoldMotion},
        {"popMotion", QT_TRANSLATE_NOOP("Effects", "Pop Motion"), "Video Transitions/Motion", PopMotion},
        {"pullMotion", QT_TRANSLATE_NOOP("Effects", "Pull Motion"), "Video Transitions/Motion", PullMotion},
        {"spinMotion", QT_TRANSLATE_NOOP("Effects", "Spin Motion"), "Video Transitions/Motion", SpinMotion},
        {"springMotion", QT_TRANSLATE_NOOP("Effects", "Spring Motion"), "Video Transitions/Motion", SpringMotion},
        {"travelMotion", QT_TRANSLATE_NOOP("Effects", "Travel Motion"), "Video Transitions/Motion", TravelMotion},
        {"roll3D", QT_TRANSLATE_NOOP("Effects", "3D Roll"), "Video Transitions/Slide", Roll3D},
        {"filmRoll", QT_TRANSLATE_NOOP("Effects", "Film Roll"), "Video Transitions/Slide", FilmRoll},
        {"pushModern", QT_TRANSLATE_NOOP("Effects", "Push"), "Video Transitions/Slide", PushM},
        {"rollTransition", QT_TRANSLATE_NOOP("Effects", "Roll"), "Video Transitions/Slide", RollT},
        {"slideModern", QT_TRANSLATE_NOOP("Effects", "Slide"), "Video Transitions/Slide", SlideM},
        {"splitModern", QT_TRANSLATE_NOOP("Effects", "Split"), "Video Transitions/Slide", SplitM},
        {"stretchTransition", QT_TRANSLATE_NOOP("Effects", "Stretch"), "Video Transitions/Slide", Stretch},
        {"whipModern", QT_TRANSLATE_NOOP("Effects", "Whip"), "Video Transitions/Slide", WhipM},
        {"spin3D", QT_TRANSLATE_NOOP("Effects", "3D Spin"), "Video Transitions/Transformers", Spin3D},
        {"spinback3D", QT_TRANSLATE_NOOP("Effects", "3D Spinback"), "Video Transitions/Transformers", Spinback3D},
        {"frameTransition", QT_TRANSLATE_NOOP("Effects", "Frame"), "Video Transitions/Transformers", FrameT},
        {"louver", QT_TRANSLATE_NOOP("Effects", "Louver"), "Video Transitions/Transformers", Louver},
        {"mirrorTransition", QT_TRANSLATE_NOOP("Effects", "Mirror"), "Video Transitions/Transformers", MirrorT},
        {"slice", QT_TRANSLATE_NOOP("Effects", "Slice"), "Video Transitions/Transformers", SliceT},
        {"waveTransition", QT_TRANSLATE_NOOP("Effects", "Wave"), "Video Transitions/Transformers", WaveT},
        {"linearWipeModern", QT_TRANSLATE_NOOP("Effects", "Linear Wipe"), "Video Transitions/Wipe", LinearWipeM},
        {"neonWipe", QT_TRANSLATE_NOOP("Effects", "Neon Wipe"), "Video Transitions/Wipe", NeonWipe},
        {"panelWipe", QT_TRANSLATE_NOOP("Effects", "Panel Wipe"), "Video Transitions/Wipe", PanelWipe},
        {"plateauWipe", QT_TRANSLATE_NOOP("Effects", "Plateau Wipe"), "Video Transitions/Wipe", PlateauWipe},
        {"radialWipeModern", QT_TRANSLATE_NOOP("Effects", "Radial Wipe"), "Video Transitions/Wipe", RadialWipeM},
        {"softWipe", QT_TRANSLATE_NOOP("Effects", "Soft Wipe"), "Video Transitions/Wipe", SoftWipe},
        {"starWipe", QT_TRANSLATE_NOOP("Effects", "Star Wipe"), "Video Transitions/Wipe", StarWipe},
        {"stretchWipe", QT_TRANSLATE_NOOP("Effects", "Stretch Wipe"), "Video Transitions/Wipe", StretchWipe},
        {"motionCamera", QT_TRANSLATE_NOOP("Effects", "Motion Camera"), "Video Transitions/Smart Tools", MotionCamera},
        {"motionTween", QT_TRANSLATE_NOOP("Effects", "Motion Tween"), "Video Transitions/Smart Tools", MotionTween},
        {"shapeDissolve", QT_TRANSLATE_NOOP("Effects", "Shape Dissolve"), "Video Transitions/Smart Tools", ShapeDissolve},
        {"shapeFlow", QT_TRANSLATE_NOOP("Effects", "Shape Flow"), "Video Transitions/Smart Tools", ShapeFlow},
        // Before Wipe had a direction setting these were transitions of
        // their own; old projects still open with them.
        // Cross Dissolve with a Focus Amount (drawnType()); never a clip's own type.
        {"focusDissolve", QT_TRANSLATE_NOOP("Effects", "Cross Dissolve"), "Video Transitions/Dissolve", FocusDissolve, true, false},
        {"wipeLeft", QT_TRANSLATE_NOOP("Effects", "Wipe Left"), "Video Transitions/Wipe", Wipe, true, false},
        {"wipeUp", QT_TRANSLATE_NOOP("Effects", "Wipe Up"), "Video Transitions/Wipe", Wipe, true, false},
        {"wipeDown", QT_TRANSLATE_NOOP("Effects", "Wipe Down"), "Video Transitions/Wipe", Wipe, true, false},
        {"crossfade", QT_TRANSLATE_NOOP("Effects", "Constant Gain"), "Audio Transitions/Crossfade", 0, false},
        {"constantPower", QT_TRANSLATE_NOOP("Effects", "Constant Power"), "Audio Transitions/Crossfade", 0, false},
        {"exponential", QT_TRANSLATE_NOOP("Effects", "Exponential Fade"), "Audio Transitions/Crossfade", 0, false},
        {"logarithmic", QT_TRANSLATE_NOOP("Effects", "Logarithmic Fade"), "Audio Transitions/Crossfade", 0, false},
        {"sCurve", QT_TRANSLATE_NOOP("Effects", "S-Curve"), "Audio Transitions/Crossfade", 0, false},
        {"powerSCurve", QT_TRANSLATE_NOOP("Effects", "Equal Power S-Curve"), "Audio Transitions/Crossfade", 0, false}};
    return list;
}

const Info *find(const QString &type)
{
    static const QHash<QString, int> index = [] {
        QHash<QString, int> map;
        for (int i = 0; i < all().size(); ++i)
            map.insert(all()[i].type, i);
        return map;
    }();
    const auto it = index.constFind(type);
    return it == index.constEnd() ? nullptr : &all()[*it];
}

bool twoSided(const QString &type)
{
    const Info *info = find(type);
    return info && info->video && info->kind > 0;
}

QString drawnType(const QString &type, const QVariantMap &settings)
{
    if (type == QLatin1String("dissolve") && settings.value("focus").toDouble() > 0)
        return QStringLiteral("focusDissolve");
    return type;
}

// ---- Settings ----------------------------------------------------------------------

namespace {

QVariantMap number(const QString &key, const QString &label, double value, double min, double max,
                   const QString &suffix = {}, double step = 1, int decimals = 0)
{
    return {{"key", key}, {"label", label}, {"kind", "number"}, {"defaultValue", value}, {"min", min}, {"max", max},
            {"step", step}, {"decimals", decimals}, {"suffix", suffix}};
}

QVariantMap choice(const QString &key, const QString &label, const QStringList &choices, int value = 0)
{
    return {{"key", key}, {"label", label}, {"kind", "choice"}, {"defaultValue", value}, {"choices", choices}};
}

QVariantMap toggle(const QString &key, const QString &label, bool value = false)
{
    return {{"key", key}, {"label", label}, {"kind", "bool"}, {"defaultValue", value}};
}

QVariantMap color(const QString &key, const QString &label, const QString &value)
{
    return {{"key", key}, {"label", label}, {"kind", "color"}, {"defaultValue", value}};
}

QStringList corners() { return {tr("From Top Left"), tr("From Top Right"), tr("From Bottom Left"), tr("From Bottom Right")}; }
QStringList sides() { return {tr("From Right"), tr("From Left"), tr("From Bottom"), tr("From Top")}; }
QStringList axes() { return {tr("Horizontal"), tr("Vertical")}; }

// Border Width, Border Color, Reverse and Anti-aliasing Quality, which
// every shape transition has in Premiere.
QVariantList edgeSettings()
{
    return {number("border", tr("Border Width"), 0, 0, 200, " px"), color("borderColor", tr("Border Color"), "#000000"),
            toggle("reverse", tr("Reverse")),
            choice("antiAliasing", tr("Anti-aliasing Quality"), {tr("Off"), tr("Low"), tr("Medium"), tr("High")}, 1)};
}

QVariantList centerSettings()
{
    return {number("centerX", tr("Center X"), 50, 0, 100, "%"), number("centerY", tr("Center Y"), 50, 0, 100, "%")};
}

}

// ---- The modern transitions' settings ---------------------------------------------------
//
// One table both builds the settings Effect Controls shows and reads them
// into Params, so the two never drift. Each setting lands in a field of
// Params, multiplied by its scale.

namespace {

enum Target { TA, TB, TC, TD, TE, TF, TAngle, TColor1, TColor2, TSeed, TDir, TCenterX, TCenterY, TEasing };

struct Spec {
    const char *key;
    const char *label;
    char kind;          // n number, c choice, k color
    double value;       // default (a color's default is in `color`)
    double min, max;
    const char *suffix;
    Target target;
    double scale = 1;
    QStringList choices = {};
    const char *color = nullptr;
};

QStringList fourSides() { return {tr("From Left"), tr("From Right"), tr("From Top"), tr("From Bottom")}; }
QStringList eightSides()
{
    return {tr("From Left"), tr("From Right"), tr("From Top"), tr("From Bottom"), tr("From Top Left"),
            tr("From Top Right"), tr("From Bottom Left"), tr("From Bottom Right")};
}
QStringList twoAxes() { return {tr("Horizontal"), tr("Vertical")}; }
QStringList easings() { return {tr("Linear"), tr("Ease In"), tr("Ease Out"), tr("Ease In and Out")}; }
constexpr double kRad = M_PI / 180;

Spec angleSpec(double value) { return {"angle", QT_TRANSLATE_NOOP("Effects", "Angle"), 'n', value, -360, 360, "°", TAngle}; }
Spec centerXSpec(double value = 50) { return {"centerX", QT_TRANSLATE_NOOP("Effects", "Center X"), 'n', value, 0, 100, "%", TCenterX, 0.01}; }
Spec centerYSpec(double value = 50) { return {"centerY", QT_TRANSLATE_NOOP("Effects", "Center Y"), 'n', value, 0, 100, "%", TCenterY, 0.01}; }
Spec seedSpec() { return {"seed", QT_TRANSLATE_NOOP("Effects", "Random Seed"), 'n', 0, 0, 9999, "", TSeed}; }
Spec colorSpec(const char *key, const char *label, const char *value, Target target = TColor1)
{
    Spec spec{key, label, 'k', 0, 0, 0, "", target};
    spec.color = value;
    return spec;
}
Spec choiceSpec(const char *key, const char *label, const QStringList &choices, Target target, double value = 0)
{
    return {key, label, 'c', value, 0, double(choices.size() - 1), "", target, 1, choices};
}
Spec amount(const char *key, const char *label, double value, Target target, double scale = 0.01, double max = 200)
{
    return {key, label, 'n', value, 0, max, "%", target, scale};
}

// Every modern kind's settings, in Effect Controls' order; Easing comes last.
QVector<Spec> modernSpecs(int kind)
{
    using T = QVector<Spec>;
    const auto L = [](const char *text) { return text; };
    switch (kind) {
    case BlurDissolve: return T{amount("blur", L(QT_TRANSLATE_NOOP("Effects", "Blur Amount")), 100, TA)};
    case DipToColor:
        return T{colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#000000"),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Blur Amount"), 0, TA)};
    case LumaFade:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), {tr("Light to Dark"), tr("Dark to Light")}, TB),
                 amount("softness", QT_TRANSLATE_NOOP("Effects", "Softness"), 20, TA, 0.01, 100)};
    case BurnAlpha:
        return T{amount("scale", QT_TRANSLATE_NOOP("Effects", "Pattern Scale"), 30, TA, 1, 100),
                 amount("edge", QT_TRANSLATE_NOOP("Effects", "Edge Width"), 10, TB, 0.01, 100),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Edge Color"), "#ff7a1a"), seedSpec()};
    case MosaicT: return T{amount("tile", QT_TRANSLATE_NOOP("Effects", "Tile Size"), 20, TA, 0.01, 100), seedSpec()};
    case DirectionalBlurT: return T{angleSpec(0), amount("amount", QT_TRANSLATE_NOOP("Effects", "Blur Amount"), 100, TA)};
    case RadialBlurT:
        return T{{"amount", QT_TRANSLATE_NOOP("Effects", "Blur Angle"), 'n', 60, 0, 720, "°", TA, kRad}, centerXSpec(), centerYSpec()};
    case ZoomBlurT: case CrossZoomT:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Blur Amount"), 100, TA), centerXSpec(), centerYSpec()};
    case Flash:
        return T{colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#ffffff"),
                 amount("brightness", QT_TRANSLATE_NOOP("Effects", "Brightness"), 100, TA)};
    case GlowT:
        return T{amount("intensity", QT_TRANSLATE_NOOP("Effects", "Intensity"), 100, TA),
                 amount("threshold", QT_TRANSLATE_NOOP("Effects", "Threshold"), 50, TB, 0.01, 100),
                 amount("radius", QT_TRANSLATE_NOOP("Effects", "Radius"), 50, TC)};
    case LensBlurT:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Blur Amount"), 100, TA),
                 choiceSpec("bokeh", QT_TRANSLATE_NOOP("Effects", "Bokeh Shape"),
                            {tr("Circle"), tr("Triangle"), tr("Square"), tr("Pentagon"), tr("Hexagon"), tr("Octagon")}, TB),
                 amount("highlights", QT_TRANSLATE_NOOP("Effects", "Highlight Boost"), 50, TC),
                 {"angle", QT_TRANSLATE_NOOP("Effects", "Iris Rotation"), 'n', 0, -360, 360, "°", TAngle}};
    case LightSweep:
        return T{angleSpec(30), amount("width", QT_TRANSLATE_NOOP("Effects", "Width"), 20, TA, 0.01, 100),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#fff4dc"),
                 amount("intensity", QT_TRANSLATE_NOOP("Effects", "Intensity"), 100, TB)};
    case Phosphor:
        return T{amount("glow", QT_TRANSLATE_NOOP("Effects", "Glow"), 100, TA),
                 amount("trails", QT_TRANSLATE_NOOP("Effects", "Trails"), 50, TB, 0.01, 100)};
    case SolarizeT:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 100, TA, 0.01, 100),
                 amount("threshold", QT_TRANSLATE_NOOP("Effects", "Threshold"), 50, TB, 0.01, 100)};
    case Stripe:
        return T{{"stripes", QT_TRANSLATE_NOOP("Effects", "Stripes"), 'n', 8, 1, 64, "", TA}, angleSpec(90),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#ffffff"),
                 amount("intensity", QT_TRANSLATE_NOOP("Effects", "Intensity"), 100, TB), seedSpec()};
    case Ray:
        return T{amount("intensity", QT_TRANSLATE_NOOP("Effects", "Intensity"), 100, TA),
                 {"rays", QT_TRANSLATE_NOOP("Effects", "Rays"), 'n', 24, 1, 128, "", TB},
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#fff2d0"), centerXSpec(), centerYSpec()};
    case Flare:
        return T{amount("intensity", QT_TRANSLATE_NOOP("Effects", "Intensity"), 100, TA),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#ffd8a0"), centerXSpec(20), centerYSpec(30)};
    case ChromaLeaks: return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 100, TA), seedSpec()};
    case LightLeak:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 100, TA),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#ff8a30"), seedSpec()};
    case BurnChroma:
        return T{amount("scale", QT_TRANSLATE_NOOP("Effects", "Pattern Scale"), 30, TA, 1, 100),
                 amount("edge", QT_TRANSLATE_NOOP("Effects", "Edge Width"), 10, TB, 0.01, 100),
                 amount("chroma", QT_TRANSLATE_NOOP("Effects", "Chromatic Distortion"), 50, TC, 0.04), seedSpec()};
    case Chaos:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 100, TA),
                 {"blocks", QT_TRANSLATE_NOOP("Effects", "Blocks"), 'n', 16, 2, 100, "", TB}, seedSpec()};
    case Earthquake:
        return T{amount("strength", QT_TRANSLATE_NOOP("Effects", "Shake Strength"), 100, TA),
                 {"speed", QT_TRANSLATE_NOOP("Effects", "Shake Speed"), 'n', 20, 1, 100, "", TB}, seedSpec()};
    case FlickerT:
        return T{{"flashes", QT_TRANSLATE_NOOP("Effects", "Flashes"), 'n', 6, 1, 40, "", TA},
                 amount("distortion", QT_TRANSLATE_NOOP("Effects", "Distortion"), 30, TB),
                 amount("color", QT_TRANSLATE_NOOP("Effects", "Color"), 30, TC, 0.01, 100), seedSpec()};
    case Glass:
        return T{{"blocks", QT_TRANSLATE_NOOP("Effects", "Blocks"), 'n', 8, 1, 64, "", TA},
                 amount("refraction", QT_TRANSLATE_NOOP("Effects", "Refraction"), 50, TB), seedSpec()};
    case Glitch:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 100, TA),
                 amount("split", QT_TRANSLATE_NOOP("Effects", "RGB Split"), 50, TB),
                 {"tears", QT_TRANSLATE_NOOP("Effects", "Signal Tears"), 'n', 20, 0, 100, "", TC}, seedSpec()};
    case Grunge:
        return T{amount("scratches", QT_TRANSLATE_NOOP("Effects", "Scratches"), 50, TA, 0.01, 100),
                 amount("dust", QT_TRANSLATE_NOOP("Effects", "Dust"), 50, TB, 0.01, 100),
                 amount("strobe", QT_TRANSLATE_NOOP("Effects", "Strobe"), 50, TC, 0.01, 100), seedSpec()};
    case Kaleidoscope:
        return T{{"segments", QT_TRANSLATE_NOOP("Effects", "Segments"), 'n', 6, 2, 32, "", TA},
                 {"rotation", QT_TRANSLATE_NOOP("Effects", "Rotation"), 'n', 180, -1440, 1440, "°", TB, kRad}, centerXSpec(), centerYSpec()};
    case Liquid:
        return T{amount("amount", QT_TRANSLATE_NOOP("Effects", "Amount"), 50, TA),
                 amount("scale", QT_TRANSLATE_NOOP("Effects", "Scale"), 30, TB, 1, 100), seedSpec()};
    case TvPower:
        return T{colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Line Color"), "#e8f4ff"),
                 amount("glow", QT_TRANSLATE_NOOP("Effects", "Glow"), 100, TA)};
    case VhsDamage:
        return T{amount("noise", QT_TRANSLATE_NOOP("Effects", "Noise"), 50, TA, 0.01, 100),
                 amount("colorLoss", QT_TRANSLATE_NOOP("Effects", "Color Loss"), 50, TB, 0.01, 100),
                 amount("slip", QT_TRANSLATE_NOOP("Effects", "Frame Slip"), 50, TC, 0.01, 100), seedSpec()};
    case BlockMotion:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), sides(), TDir),
                 amount("depth", QT_TRANSLATE_NOOP("Effects", "Depth"), 50, TA)};
    case FlipMotion:
        return T{choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Flip"), twoAxes(), TB),
                 amount("depth", QT_TRANSLATE_NOOP("Effects", "Depth"), 50, TA)};
    case FoldMotion: return T{choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Fold"), twoAxes(), TB)};
    case PopMotion: return T{amount("overshoot", QT_TRANSLATE_NOOP("Effects", "Overshoot"), 30, TA)};
    case PullMotion:
        return T{amount("zoom", QT_TRANSLATE_NOOP("Effects", "Zoom"), 100, TA),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TB)};
    case SpinMotion:
        return T{{"turns", QT_TRANSLATE_NOOP("Effects", "Turns"), 'n', 1, 0.25, 8, "", TA},
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TB),
                 amount("zoom", QT_TRANSLATE_NOOP("Effects", "Zoom"), 50, TC)};
    case SpringMotion:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), fourSides(), TDir),
                 amount("bounce", QT_TRANSLATE_NOOP("Effects", "Bounciness"), 50, TA, 0.01, 100),
                 {"frequency", QT_TRANSLATE_NOOP("Effects", "Bounces"), 'n', 3, 0.5, 10, "", TB}};
    case TravelMotion:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), eightSides(), TDir),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TA)};
    case Roll3D: return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), fourSides(), TDir)};
    case FilmRoll:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), {tr("Up"), tr("Down")}, TDir),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TA),
                 amount("line", QT_TRANSLATE_NOOP("Effects", "Frame Line"), 20, TB, 0.01, 100)};
    case RollT: return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), {tr("Clockwise"), tr("Counterclockwise")}, TDir)};
    case PushM: return T{angleSpec(180), amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TA)};
    case SlideM:
        return T{angleSpec(180),
                 choiceSpec("style", QT_TRANSLATE_NOOP("Effects", "Motion Style"), {tr("Linear"), tr("Eased"), tr("Bounce"), tr("Elastic")}, TE, 1),
                 {"speed", QT_TRANSLATE_NOOP("Effects", "Speed"), 'n', 100, 100, 400, "%", TA, 0.01},
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 30, TB),
                 amount("bounce", QT_TRANSLATE_NOOP("Effects", "Bounce"), 30, TC, 0.01, 100)};
    case SplitM:
        return T{{"sections", QT_TRANSLATE_NOOP("Effects", "Sections"), 'n', 2, 1, 32, "", TA},
                 choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Orientation"), twoAxes(), TB)};
    case Stretch: case StretchWipe:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), fourSides(), TDir),
                 amount("amount", QT_TRANSLATE_NOOP("Effects", "Stretch"), 50, TA)};
    case WhipM: return T{angleSpec(180), amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 100, TA)};
    case Spin3D:
        return T{choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Axis"), {tr("Vertical"), tr("Horizontal")}, TB),
                 {"turns", QT_TRANSLATE_NOOP("Effects", "Turns"), 'n', 1, 1, 8, "", TC},
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TA)};
    case Spinback3D:
        return T{choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Axis"), {tr("Vertical"), tr("Horizontal")}, TB),
                 amount("windup", QT_TRANSLATE_NOOP("Effects", "Wind-up"), 30, TC, 0.01, 100),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TA)};
    case FrameT:
        return T{{"width", QT_TRANSLATE_NOOP("Effects", "Border Width"), 'n', 3, 0, 25, "%", TA, 0.01},
                 choiceSpec("style", QT_TRANSLATE_NOOP("Effects", "Animation"), {tr("Scale"), tr("Slide")}, TB),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Border Color"), "#ffffff")};
    case Louver:
        return T{{"blades", QT_TRANSLATE_NOOP("Effects", "Blades"), 'n', 8, 1, 64, "", TA},
                 choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Orientation"), twoAxes(), TB)};
    case MirrorT: return T{choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Mirror Axis"), {tr("Vertical"), tr("Horizontal")}, TB)};
    case SliceT:
        return T{{"slices", QT_TRANSLATE_NOOP("Effects", "Slices"), 'n', 8, 1, 64, "", TA},
                 amount("stagger", QT_TRANSLATE_NOOP("Effects", "Stagger"), 50, TB, 0.01, 100),
                 choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Orientation"), twoAxes(), TC),
                 choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), {tr("Forward"), tr("Backward")}, TDir), seedSpec()};
    case WaveT:
        return T{amount("amplitude", QT_TRANSLATE_NOOP("Effects", "Amplitude"), 50, TA),
                 {"frequency", QT_TRANSLATE_NOOP("Effects", "Frequency"), 'n', 4, 0.5, 40, "", TB},
                 choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Orientation"), twoAxes(), TC)};
    case LinearWipeM: return T{angleSpec(0), amount("feather", QT_TRANSLATE_NOOP("Effects", "Feather"), 5, TA, 0.01, 100)};
    case NeonWipe:
        return T{angleSpec(0), colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Edge Color"), "#19e6ff"),
                 amount("glow", QT_TRANSLATE_NOOP("Effects", "Glow"), 50, TA),
                 amount("width", QT_TRANSLATE_NOOP("Effects", "Edge Width"), 50, TB, 0.1)};
    case PanelWipe:
        return T{{"panels", QT_TRANSLATE_NOOP("Effects", "Panels"), 'n', 5, 1, 32, "", TA},
                 choiceSpec("axis", QT_TRANSLATE_NOOP("Effects", "Orientation"), {tr("Vertical"), tr("Horizontal")}, TB),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Glass Tint"), "#b0d8ff")};
    case PlateauWipe: return T{{"tiles", QT_TRANSLATE_NOOP("Effects", "Tiles Across"), 'n', 6, 1, 40, "", TA}};
    case RadialWipeM:
        return T{{"sides", QT_TRANSLATE_NOOP("Effects", "Shape"), 'c', 0, 0, 5, "", TA, 1,
                  {tr("Round"), tr("Triangle"), tr("Square"), tr("Pentagon"), tr("Hexagon"), tr("Octagon")}},
                 amount("feather", QT_TRANSLATE_NOOP("Effects", "Feather"), 5, TB, 0.01, 100),
                 {"angle", QT_TRANSLATE_NOOP("Effects", "Rotation"), 'n', 0, -360, 360, "°", TAngle}, centerXSpec(), centerYSpec()};
    case SoftWipe: return T{angleSpec(0), amount("softness", QT_TRANSLATE_NOOP("Effects", "Softness"), 50, TA, 0.01, 100)};
    case StarWipe:
        return T{{"points", QT_TRANSLATE_NOOP("Effects", "Points"), 'n', 5, 3, 24, "", TA},
                 amount("inner", QT_TRANSLATE_NOOP("Effects", "Inner Radius"), 45, TB, 0.01, 100),
                 amount("feather", QT_TRANSLATE_NOOP("Effects", "Feather"), 2, TC, 0.01, 100),
                 {"angle", QT_TRANSLATE_NOOP("Effects", "Rotation"), 'n', 0, -360, 360, "°", TAngle}, centerXSpec(), centerYSpec()};
    case ShapeDissolve:
        return T{choiceSpec("shape", QT_TRANSLATE_NOOP("Effects", "Shape"),
                            {tr("Circle"), tr("Square"), tr("Diamond"), tr("Star"), tr("Hexagon"), tr("Triangle")}, TB),
                 {"size", QT_TRANSLATE_NOOP("Effects", "Shapes Across"), 'n', 12, 1, 100, "", TA}, angleSpec(0),
                 {"motion", QT_TRANSLATE_NOOP("Effects", "Rotation"), 'n', 90, -1440, 1440, "°", TC, kRad},
                 amount("feather", QT_TRANSLATE_NOOP("Effects", "Feather"), 20, TD, 0.01, 100),
                 amount("timing", QT_TRANSLATE_NOOP("Effects", "Timing Spread"), 60, TE, 0.01, 95)};
    case ShapeFlow:
        return T{choiceSpec("shape", QT_TRANSLATE_NOOP("Effects", "Shape"), {tr("Circle"), tr("Square"), tr("Diamond"), tr("Hexagon")}, TB),
                 {"size", QT_TRANSLATE_NOOP("Effects", "Shapes Across"), 'n', 8, 1, 60, "", TA}, angleSpec(0),
                 amount("flow", QT_TRANSLATE_NOOP("Effects", "Flow"), 60, TC, 0.01, 100),
                 amount("lead", QT_TRANSLATE_NOOP("Effects", "Color Lead"), 25, TD, 0.01, 90),
                 amount("timing", QT_TRANSLATE_NOOP("Effects", "Timing Spread"), 70, TE, 0.01, 95),
                 colorSpec("color", QT_TRANSLATE_NOOP("Effects", "Color"), "#ff5a36"), seedSpec()};
    case MotionTween:
        // The in-betweens come from the two clips' Motion (position, scale
        // and rotation); these shape how A hands over to B.
        return T{amount("crossfade", QT_TRANSLATE_NOOP("Effects", "Crossfade"), 40, TA, 0.01, 100)};
    case MotionCamera:
        return T{choiceSpec("direction", QT_TRANSLATE_NOOP("Effects", "Direction"), fourSides(), TDir),
                 amount("zoom", QT_TRANSLATE_NOOP("Effects", "Zoom"), 60, TA),
                 amount("blur", QT_TRANSLATE_NOOP("Effects", "Motion Blur"), 50, TB)};
    default: return {};
    }
}

// Radial Wipe's and Lens Blur's shape menus as polygon sides (0 round).
double sidesFor(int index)
{
    static const double sides[6] = {0, 3, 4, 5, 6, 8};
    return sides[qBound(0, index, 5)];
}

QVariantMap specMap(const Spec &spec)
{
    const QString label = tr(spec.label);
    if (spec.kind == 'k')
        return color(spec.key, label, spec.color);
    if (spec.kind == 'c')
        return choice(spec.key, label, spec.choices, int(spec.value));
    QVariantMap map = number(spec.key, label, spec.value, spec.min, spec.max, spec.suffix);
    if (spec.max - spec.min <= 10) {
        map["step"] = 0.05;
        map["decimals"] = 2;
    }
    return map;
}

}

bool isModern(const QString &type)
{
    const Info *info = find(type);
    return info && info->video && info->kind >= BlurDissolve;
}

QVariantMap surprise(const QString &type, quint32 seed)
{
    // A new look per click: each setting picked at random near the range
    // that looks good (around its default), centers kept in the middle
    // area, colors bright, a new random seed and easing.
    QVariantMap out;
    const Info *info = find(type);
    if (type == QLatin1String("dissolve")) {
        // Cross Dissolve: a new curve, and a focus somewhere in the middle
        // area (sometimes none, sometimes inverted).
        QRandomGenerator random(seed);
        out.insert("easeIn", random.bounded(101));
        out.insert("easeOut", random.bounded(101));
        out.insert("focus", random.bounded(3) == 0 ? 0 : 20 + random.bounded(81));
        out.insert("centerX", 25 + random.bounded(51));
        out.insert("centerY", 25 + random.bounded(51));
        out.insert("invertFocus", random.bounded(4) == 0);
        return out;
    }
    if (!info || !info->video || info->kind < BlurDissolve)
        return out;
    QRandomGenerator random(seed);
    const auto between = [&](double a, double b) { return a + (b - a) * random.generateDouble(); };
    for (const Spec &spec : modernSpecs(info->kind)) {
        if (spec.kind == 'c') {
            out.insert(spec.key, random.bounded(int(spec.choices.size())));
        } else if (spec.kind == 'k') {
            out.insert(spec.key, QColor::fromHsvF(float(random.generateDouble()), float(between(0.5, 1)), float(between(0.8, 1))).name());
        } else if (spec.target == TSeed) {
            out.insert(spec.key, random.bounded(int(spec.max) + 1));
        } else if (spec.target == TCenterX || spec.target == TCenterY) {
            out.insert(spec.key, std::round(between(25, 75)));
        } else if (spec.target == TAngle) {
            out.insert(spec.key, std::round(between(-180, 180)));
        } else {
            const double lo = spec.value > 0 ? std::max(spec.min, spec.value * 0.3) : spec.min;
            const double hi = spec.value > 0 ? std::min(spec.max, spec.value * 2) : spec.min + (spec.max - spec.min) * 0.5;
            const double v = between(lo, hi);
            out.insert(spec.key, spec.max - spec.min > 20 ? std::round(v) : std::round(v * 100) / 100);
        }
    }
    out.insert("easing", random.bounded(4));
    return out;
}

QVariantList settingsFor(const QString &type)
{
    const Info *info = find(type);
    // Cross Dissolve's focus: the dissolve spreads out from a point (or in
    // towards it), as Premiere 26's.
    if (type == QLatin1String("dissolve") || type == QLatin1String("focusDissolve"))
        return {number("focus", tr("Focus Amount"), 0, 0, 100, {}, 1, 1), number("centerX", tr("Focus Position X"), 50, 0, 100, "%"),
                number("centerY", tr("Focus Position Y"), 50, 0, 100, "%"), toggle("invertFocus", tr("Invert Focus"))};
    if (!info || !info->video || info->kind == 0)
        return {};
    if (info->kind >= BlurDissolve) {
        QVariantList list;
        for (const Spec &spec : modernSpecs(info->kind))
            list.append(specMap(spec));
        list.append(choice("easing", tr("Easing"), easings(), 3));
        return list;
    }
    const QVariantMap reverse = toggle("reverse", tr("Reverse"));
    switch (info->kind) {
    case Wipe:
        if (type != "wipe")
            return edgeSettings();
        return QVariantList{choice("direction", tr("Direction"),
                                   {tr("Left to Right"), tr("Right to Left"), tr("Top to Bottom"), tr("Bottom to Top"),
                                    tr("Top Left to Bottom Right"), tr("Top Right to Bottom Left"),
                                    tr("Bottom Left to Top Right"), tr("Bottom Right to Top Left")})}
               + edgeSettings();
    case BarnDoors: return QVariantList{choice("direction", tr("Direction"), {tr("Vertical"), tr("Horizontal")})} + edgeSettings();
    case IrisRound: case IrisBox: case IrisCross: case IrisDiamond: case ClockWipe: case WedgeWipe:
        return centerSettings() + edgeSettings();
    case Pinwheel: return QVariantList{number("wedges", tr("Wedges"), 8, 1, 32)} + centerSettings() + edgeSettings();
    case BandWipe: return QVariantList{number("bands", tr("Bands"), 7, 1, 64), choice("direction", tr("Direction"), axes())} + edgeSettings();
    case VenetianBlinds: return QVariantList{number("bands", tr("Bands"), 8, 1, 64), choice("direction", tr("Direction"), axes())} + edgeSettings();
    case CheckerWipe: case CheckerBoard:
        return QVariantList{number("slicesX", tr("Horizontal Slices"), 8, 1, 64), number("slicesY", tr("Vertical Slices"), 8, 1, 64)}
               + edgeSettings();
    case RandomBlocks: case SpiralBoxes: case ZigZagBlocks:
        return QVariantList{number("wide", tr("Wide"), type == "randomBlocks" ? 16 : 10, 1, 100),
                            number("high", tr("High"), type == "randomBlocks" ? 10 : 6, 1, 100)} + edgeSettings();
    case RandomWipe:
        return QVariantList{number("wide", tr("Wide"), 16, 1, 100), number("high", tr("High"), 10, 1, 100),
                            choice("direction", tr("Direction"),
                                   {tr("Top to Bottom"), tr("Bottom to Top"), tr("Left to Right"), tr("Right to Left")})}
               + edgeSettings();
    case Inset: case RadialWipe: return QVariantList{choice("direction", tr("Start"), corners())} + edgeSettings();
    case PaintSplatter: return edgeSettings();
    case GradientWipe:
        return {{QVariantMap{{"key", "gradient"}, {"label", tr("Gradient Image")}, {"kind", "file"}, {"defaultValue", ""}}},
                number("softness", tr("Softness"), 10, 0, 100, "%"), reverse};
    case PagePeel: case PageTurn:
        return {choice("direction", tr("Start"), corners()), reverse,
                choice("antiAliasing", tr("Anti-aliasing Quality"), {tr("Off"), tr("Low"), tr("Medium"), tr("High")}, 1)};
    case Push: case Slide: case Whip: case CubeSpin: return {choice("direction", tr("Direction"), sides()), reverse};
    case BandSlide: return {number("bands", tr("Bands"), 7, 1, 64), choice("direction", tr("Direction"), axes()), reverse};
    case Split: return {choice("direction", tr("Direction"), axes())};
    case FlipOver:
        return {choice("direction", tr("Direction"), axes()), number("bands", tr("Bands"), 1, 1, 32),
                color("fill", tr("Fill Color"), "#808080"), reverse};
    case VrIris: return centerSettings() + QVariantList{number("feather", tr("Feather"), 10, 0, 90, "°")};
    case VrGradient: return {number("softness", tr("Transition Softness"), 20, 0, 100, "%"), toggle("invert", tr("Invert Gradient"))};
    case VrBlocks:
        return {number("wide", tr("Blocks Wide"), 24, 1, 200), number("high", tr("Blocks High"), 12, 1, 100),
                number("feather", tr("Feather"), 30, 0, 100, "%")};
    case VrChromaLeaks: case VrLightLeaks: return {number("amount", tr("Amount"), 100, 0, 200, "%")};
    case VrLightRays:
        return centerSettings() + QVariantList{number("amount", tr("Amount"), 100, 0, 200, "%"), number("rays", tr("Rays"), 12, 1, 64)};
    case VrMobius: return centerSettings() + QVariantList{number("twist", tr("Twist"), 90, -720, 720, "°")};
    case VrBlur: return {number("blur", tr("Blur Intensity"), 50, 0, 100)};
    default: return {};
    }
}

QVariant settingValue(const QString &type, const QVariantMap &settings, const QString &key)
{
    if (settings.contains(key))
        return settings.value(key);
    for (const QVariant &entry : settingsFor(type)) {
        const QVariantMap map = entry.toMap();
        if (map.value("key").toString() == key)
            return map.value("defaultValue");
    }
    return {};
}

namespace {

// Gradient Wipe pictures, loaded once per file.
QImage gradientImage(const QString &path)
{
    static QMutex mutex;
    static QHash<QString, QImage> cache;
    if (path.isEmpty())
        return {};
    // By path and modification time: a replaced gradient file shows, and a
    // file that didn't exist (or failed to load) is looked at again once it
    // changes.
    const QFileInfo info(path);
    const QString key = path + QLatin1Char('|') + QString::number(info.exists() ? info.lastModified().toMSecsSinceEpoch() : -1);
    QMutexLocker lock(&mutex);
    auto it = cache.find(key);
    if (it == cache.end()) {
        QImage image = imageload::loadAny(path);
        if (!image.isNull())
            image = image.convertToFormat(QImage::Format_Grayscale8).convertToFormat(QImage::Format_RGBA8888);
        if (cache.size() > 16)
            cache.clear();
        it = cache.insert(key, image);
    }
    return *it;
}

}

double audioFadeGain(const QString &type, double t, bool incoming)
{
    t = std::clamp(incoming ? t : 1 - t, 0.0, 1.0);
    if (type == "constantPower")
        return std::sin(t * M_PI / 2);
    if (type == "exponential")
        return t * t; // slow start: the old Exponential Fade
    if (type == "logarithmic")
        return std::log10(1 + 9 * t); // fast start, the ear's curve reversed
    if (type == "sCurve")
        return 0.5 - 0.5 * std::cos(t * M_PI); // halves sum to one: constant gain, eased ends
    if (type == "powerSCurve")
        return std::sin(M_PI / 2 * (t * t * (3 - 2 * t))); // squares sum to one: constant power, eased ends
    return t;
}

bool eases(const QString &type)
{
    const Info *info = find(type);
    return info && info->video && info->kind < BlurDissolve;
}

double easeDefault(const QString &type)
{
    return type == QLatin1String("dissolve") || type == QLatin1String("focusDissolve") ? 34 : 0;
}

double easeCurve(double in, double out, double t)
{
    t = qBound(0.0, t, 1.0);
    const double x1 = qBound(0.0, in, 100.0) / 100, x2 = 1 - qBound(0.0, out, 100.0) / 100;
    if ((x1 <= 0 && x2 >= 1) || t <= 0 || t >= 1)
        return t;
    // x(s) = 3(1-s)^2 s x1 + 3(1-s) s^2 x2 + s^3 rises all the way (both
    // handles inside 0..1), so halving finds s; y has its handles at 0 and 1.
    double lo = 0, hi = 1;
    for (int i = 0; i < 24; ++i) {
        const double s = (lo + hi) / 2, r = 1 - s;
        (3 * r * r * s * x1 + 3 * r * s * s * x2 + s * s * s < t ? lo : hi) = s;
    }
    const double s = (lo + hi) / 2;
    return 3 * (1 - s) * s * s + s * s * s;
}

double shapedProgress(const QString &type, const QVariantMap &settings, double t)
{
    t = qBound(0.0, t, 1.0);
    if (eases(type)) {
        const double fallback = easeDefault(type);
        const QVariant in = settings.value("easeIn"), out = settings.value("easeOut");
        const double a = in.isValid() ? in.toDouble() : fallback, b = out.isValid() ? out.toDouble() : fallback;
        if (a > 0 || b > 0)
            t = easeCurve(a, b, t);
    }
    const double start = qBound(0.0, settings.value("start", 0.0).toDouble() / 100, 1.0);
    const double end = qBound(0.0, settings.value("end", 100.0).toDouble() / 100, 1.0);
    return start + (end - start) * t;
}

Params paramsFor(const QString &type, const QVariantMap &settings, double progress)
{
    Params p;
    const Info *info = find(type);
    p.kind = info ? info->kind : 0;
    p.progress = shapedProgress(type, settings, progress);
    auto value = [&](const char *key) { return settingValue(type, settings, key); };
    p.reverse = value("reverse").toBool();
    // Anti-aliasing Quality: Off, Low, Medium, High soften the edge over
    // that many output pixels.
    const QVariant quality = value("antiAliasing");
    p.antiAlias = quality.isValid() ? qBound(0, quality.toInt(), 3) : 1;
    p.border = qMax(0.0, value("border").toDouble());
    p.borderColor = QColor(value("borderColor").toString());
    if (!p.borderColor.isValid())
        p.borderColor = Qt::black;
    p.direction = value("direction").toInt();
    if (type == "wipeLeft") p.direction = 1;
    else if (type == "wipeUp") p.direction = 3;
    else if (type == "wipeDown") p.direction = 2;
    if (value("centerX").isValid())
        p.center = QPointF(value("centerX").toDouble() / 100, value("centerY").toDouble() / 100);
    switch (p.kind) {
    case BandWipe: case VenetianBlinds: case BandSlide: case FlipOver: p.a = value("bands").toDouble(); break;
    case Pinwheel: p.a = value("wedges").toDouble(); break;
    case CheckerWipe: case CheckerBoard: p.a = value("slicesX").toDouble(); p.b = value("slicesY").toDouble(); break;
    case RandomBlocks: case RandomWipe: case SpiralBoxes: case ZigZagBlocks:
        p.a = value("wide").toDouble(); p.b = value("high").toDouble(); break;
    case GradientWipe:
        p.a = value("softness").toDouble() / 100;
        p.gradient = gradientImage(value("gradient").toString());
        break;
    case VrIris: p.a = value("feather").toDouble(); break;
    case VrGradient: p.a = value("softness").toDouble() / 100; p.b = value("invert").toBool() ? 1 : 0; break;
    case VrBlocks: p.a = value("wide").toDouble(); p.b = value("high").toDouble(); p.c = value("feather").toDouble() / 100; break;
    case VrChromaLeaks: case VrLightLeaks: p.a = value("amount").toDouble() / 100; break;
    case VrLightRays: p.a = value("amount").toDouble() / 100; p.b = value("rays").toDouble(); break;
    case VrMobius: p.a = value("twist").toDouble(); break;
    case VrBlur: p.a = value("blur").toDouble(); break;
    case FocusDissolve:
        p.a = qBound(0.0, value("focus").toDouble() / 100, 1.0);
        p.reverse = value("invertFocus").toBool();
        break;
    default: break;
    }
    if (p.kind >= BlurDissolve) {
        p.reverse = false;
        p.center = QPointF(0.5, 0.5);
        p.direction = 0;
        for (const Spec &spec : modernSpecs(p.kind)) {
            const QVariant v = settings.value(spec.key);
            if (spec.kind == 'k') {
                QColor c(v.isValid() ? v.toString() : QString::fromLatin1(spec.color));
                if (!c.isValid())
                    c = QColor(spec.color);
                (spec.target == TColor2 ? p.fill : p.borderColor) = c;
                continue;
            }
            double x = v.isValid() ? v.toDouble() : spec.value;
            if (spec.kind == 'n')
                x = qBound(spec.min, x, spec.max);
            if ((p.kind == RadialWipeM && spec.target == TA) || (p.kind == LensBlurT && spec.target == TB))
                x = sidesFor(int(x));
            x *= spec.scale;
            switch (spec.target) {
            case TA: p.a = x; break;
            case TB: p.b = x; break;
            case TC: p.c = x; break;
            case TD: p.d = x; break;
            case TE: p.e = x; break;
            case TF: p.f = x; break;
            case TAngle: p.angle = x; break;
            case TSeed: p.seed = x; break;
            case TDir: p.direction = int(x); break;
            case TCenterX: p.center.setX(x); break;
            case TCenterY: p.center.setY(x); break;
            default: break;
            }
        }
        if (p.kind == MotionTween) {
            // Where A sits (its center, fractions of the frame), how far B's
            // center is from it (frame heights), B's scale over A's (as a
            // log) and its turn: put in by pairLayers() from the clips.
            p.center = QPointF(settings.value("tweenCx", 0.5).toDouble(), settings.value("tweenCy", 0.5).toDouble());
            p.d = settings.value("tweenDx").toDouble();
            p.e = settings.value("tweenDy").toDouble();
            p.f = settings.value("tweenScale").toDouble();
            p.angle = settings.value("tweenRotation").toDouble();
        }
        const QVariant easing = settings.value("easing");
        p.easing = easing.isValid() ? qBound(0, easing.toInt(), 3) : 3;
        p.antiAlias = 1;
        p.border = 0;
        return p;
    }
    if (p.kind == FlipOver) {
        p.fill = QColor(value("fill").toString());
        if (!p.fill.isValid())
            p.fill = QColor(128, 128, 128);
    }
    return p;
}

Packed pack(const Params &p, QSizeF sequence, QSizeF output)
{
    Packed u{};
    auto put = [&](int slot, double x, double y = 0, double z = 0, double w = 0) {
        u[slot * 4] = float(x);
        u[slot * 4 + 1] = float(y);
        u[slot * 4 + 2] = float(z);
        u[slot * 4 + 3] = float(w);
    };
    const double pixels = output.width() / qMax(1.0, sequence.width());
    // The direction as flips and a turn of the frame; see toCanonical().
    bool transpose = false, flipX = false, flipY = false;
    const int d = p.direction;
    switch (p.kind) {
    case BarnDoors: case BandWipe: case VenetianBlinds: case BandSlide: case Split: case FlipOver:
        transpose = d == 1;
        break;
    case Inset: case RadialWipe: case PagePeel: case PageTurn:
        flipX = d == 1 || d == 3;
        flipY = d == 2 || d == 3;
        break;
    case Push: case Slide: case Whip: case CubeSpin: case BlockMotion:
        flipX = d == 1;
        transpose = d >= 2;
        flipY = d == 3;
        break;
    case RandomWipe:
        flipY = d == 1;
        transpose = d >= 2;
        flipX = d == 3;
        break;
    default:
        break;
    }
    if (p.reverse && moves(p.kind)) {
        // Reverse runs a moving transition the other way.
        if (transpose)
            flipY = !flipY;
        else
            flipX = !flipX;
    }
    double a = p.a, b = p.b, c = p.c;
    if (p.kind == VrBlur)
        a = p.a / 100 * 0.04 * output.width();
    put(0, p.kind, p.progress, p.reverse ? 1 : 0, p.antiAlias);
    put(1, a, b, c, p.border * pixels);
    put(2, p.borderColor.redF(), p.borderColor.greenF(), p.borderColor.blueF(), p.borderColor.alphaF());
    put(3, transpose ? 1 : 0, flipX ? 1 : 0, flipY ? 1 : 0, d);
    put(4, p.center.x(), p.center.y(), p.gradient.isNull() ? 0 : 1, p.d);
    put(5, p.fill.redF(), p.fill.greenF(), p.fill.blueF(), p.fill.alphaF());
    put(6, output.width(), output.height(), p.e, p.f);
    // Slot 7 is the renderer's; slot 8 the modern transitions' easing,
    // angle (radians) and seed.
    put(8, p.easing, p.angle * M_PI / 180, 0, p.seed);
    return u;
}

// ---- The software path --------------------------------------------------------------
//
// shaders/transition.frag line for line, on a few GLSL-like helpers, so the
// two renderers stay in step.

namespace {

// std::min, std::max and std::clamp by value. They return references, and
// MSVC 14.52 for ARM64 miscompiled one inlined deep in the shader code below:
// it loaded the float at the address it meant to pick (1.0f, 0x3f800000)
// and read through it: Earthquake crashed on Windows ARM64. Same results,
// NaN included: lesser(a, b) is std::min(a, b).
template <typename T> inline T lesser(T a, T b) { return b < a ? b : a; }
template <typename T> inline T greater(T a, T b) { return a < b ? b : a; }
template <typename T> inline T within(T v, T lo, T hi) { return v < lo ? lo : hi < v ? hi : v; }

struct vec2 {
    float x = 0, y = 0;
    vec2() = default;
    vec2(float a, float b) : x(a), y(b) {}
    explicit vec2(float a) : x(a), y(a) {}
    vec2 yx() const { return {y, x}; }
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit vec3(float a) : x(a), y(a), z(a) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0; // r, g, b, a
    vec4() = default;
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(vec3 c, float d) : x(c.x), y(c.y), z(c.z), w(d) {}
    explicit vec4(float a) : x(a), y(a), z(a), w(a) {}
    vec3 rgb() const { return {x, y, z}; }
};

inline vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline vec2 operator-(vec2 a, vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline vec2 operator*(vec2 a, vec2 b) { return {a.x * b.x, a.y * b.y}; }
inline vec2 operator/(vec2 a, vec2 b) { return {a.x / b.x, a.y / b.y}; }
inline vec2 operator*(vec2 a, float s) { return {a.x * s, a.y * s}; }
inline vec2 operator*(float s, vec2 a) { return {a.x * s, a.y * s}; }
inline vec2 operator+(vec2 a, float s) { return {a.x + s, a.y + s}; }
inline vec2 operator-(vec2 a, float s) { return {a.x - s, a.y - s}; }
inline vec2 operator-(float s, vec2 a) { return {s - a.x, s - a.y}; }
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline vec3 operator*(float s, vec3 a) { return a * s; }
inline vec3 operator/(vec3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline vec3 operator+(vec3 a, float s) { return {a.x + s, a.y + s, a.z + s}; }
inline vec4 operator+(vec4 a, vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline vec4 operator*(vec4 a, vec4 b) { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
inline vec4 operator*(vec4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline vec4 operator/(vec4 a, float s) { return {a.x / s, a.y / s, a.z / s, a.w / s}; }

inline float dot(vec2 a, vec2 b) { return a.x * b.x + a.y * b.y; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(vec2 a) { return std::sqrt(dot(a, a)); }
inline vec3 normalize(vec3 a) { return a / std::sqrt(dot(a, a)); }
inline vec2 normalize(vec2 a) { return a * (1.0f / length(a)); }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float clamp(float v, float lo, float hi) { return lesser(greater(v, lo), hi); }
inline vec2 clamp(vec2 v, vec2 lo, vec2 hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y)}; }
inline vec3 clamp(vec3 v, float lo, float hi) { return {clamp(v.x, lo, hi), clamp(v.y, lo, hi), clamp(v.z, lo, hi)}; }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }
inline vec4 mix(vec4 a, vec4 b, float t) { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t), mix(a.w, b.w, t)}; }
inline float fract(float v) { return v - std::floor(v); }
inline vec3 fract(vec3 v) { return {fract(v.x), fract(v.y), fract(v.z)}; }
inline float mod(float a, float b) { return a - b * std::floor(a / b); }
inline vec2 floor(vec2 v) { return {std::floor(v.x), std::floor(v.y)}; }
inline vec2 abs(vec2 v) { return {std::fabs(v.x), std::fabs(v.y)}; }
inline vec3 abs(vec3 v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
inline vec2 max(vec2 a, vec2 b) { return {greater(a.x, b.x), greater(a.y, b.y)}; }
inline vec2 min(vec2 a, vec2 b) { return {lesser(a.x, b.x), lesser(a.y, b.y)}; }
inline vec4 max(vec4 a, vec4 b) { return {greater(a.x, b.x), greater(a.y, b.y), greater(a.z, b.z), greater(a.w, b.w)}; }
inline vec4 min(vec4 a, vec4 b) { return {lesser(a.x, b.x), lesser(a.y, b.y), lesser(a.z, b.z), lesser(a.w, b.w)}; }
inline vec3 min(vec3 a, vec3 b) { return {lesser(a.x, b.x), lesser(a.y, b.y), lesser(a.z, b.z)}; }
inline vec3 pow(vec3 a, float e) { return {std::pow(a.x, e), std::pow(a.y, e), std::pow(a.z, e)}; }
inline float sign(float v) { return v > 0 ? 1.0f : v < 0 ? -1.0f : 0.0f; }
inline float smoothstep(float e0, float e1, float x)
{
    const float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// What transition_modern.glsl needs of GLSL on floats, with compound
// assignment and negation on the vectors.
inline float abs(float v) { return std::fabs(v); }
inline float min(float a, float b) { return lesser(a, b); }
inline float max(float a, float b) { return greater(a, b); }
inline float floor(float v) { return std::floor(v); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float sin(float v) { return std::sin(v); }
inline float cos(float v) { return std::cos(v); }
inline float asin(float v) { return std::asin(v); }
inline float exp(float v) { return std::exp(v); }
inline float pow(float a, float b) { return std::pow(a, b); }
inline float atan(float y, float x) { return std::atan2(y, x); }
inline float step(float edge, float x) { return x < edge ? 0.0f : 1.0f; }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline vec2 operator/(vec2 a, float s) { return {a.x / s, a.y / s}; }
inline vec2 operator-(vec2 a) { return {-a.x, -a.y}; }
inline vec3 operator-(vec3 a, float s) { return {a.x - s, a.y - s, a.z - s}; }
inline vec3 operator-(float s, vec3 a) { return {s - a.x, s - a.y, s - a.z}; }
inline vec4 operator-(vec4 a, vec4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline vec4 operator*(float s, vec4 a) { return a * s; }
inline vec2 &operator+=(vec2 &a, vec2 b) { return a = a + b; }
inline vec3 &operator+=(vec3 &a, vec3 b) { return a = a + b; }
inline vec4 &operator+=(vec4 &a, vec4 b) { return a = a + b; }
inline vec2 &operator*=(vec2 &a, float s) { return a = a * s; }
inline vec2 mix(vec2 a, vec2 b, float t) { return a + (b - a) * t; }
inline vec3 max(vec3 a, vec3 b) { return {greater(a.x, b.x), greater(a.y, b.y), greater(a.z, b.z)}; }
inline vec3 clamp(vec3 v, vec3 lo, vec3 hi) { return {clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z)}; }

constexpr float PI = 3.14159265359f;
constexpr float BIG = 100000.0f;

// A premultiplied picture read like a GPU texture: bilinear, clamped to
// its edge.
struct Picture {
    const uchar *bits = nullptr;
    qsizetype stride = 0;
    int width = 0, height = 0;
    explicit Picture(const QImage &image)
        : bits(image.constBits()), stride(image.bytesPerLine()), width(image.width()), height(image.height()) {}
    vec4 texel(int x, int y) const
    {
        const QRgb c = reinterpret_cast<const QRgb *>(bits + stride * y)[x];
        return {qRed(c) / 255.0f, qGreen(c) / 255.0f, qBlue(c) / 255.0f, qAlpha(c) / 255.0f};
    }
    vec4 sample(vec2 p) const
    {
        if (!bits || width <= 0 || height <= 0)
            return vec4(0.0f);
        const float fx = p.x * width - 0.5f, fy = p.y * height - 0.5f;
        const float x0f = std::floor(fx), y0f = std::floor(fy);
        const float ax = fx - x0f, ay = fy - y0f;
        const int x0 = within(int(x0f), 0, width - 1), x1 = within(int(x0f) + 1, 0, width - 1);
        const int y0 = within(int(y0f), 0, height - 1), y1 = within(int(y0f) + 1, 0, height - 1);
        return mix(mix(texel(x0, y0), texel(x1, y0), ax), mix(texel(x0, y1), texel(x1, y1), ax), ay);
    }
};

struct Shader {
    const Packed &u;
    Picture t0, t1, t2;
    vec4 timing, shape, borderColor, direction, center, fill, frame, extra;

    Shader(const Packed &packed, const QImage &a, const QImage &b, const QImage &g)
        : u(packed), t0(a), t1(b), t2(g)
    {
        auto slot = [&](int i) { return vec4(u[i * 4], u[i * 4 + 1], u[i * 4 + 2], u[i * 4 + 3]); };
        timing = slot(0);
        shape = slot(1);
        borderColor = slot(2);
        direction = slot(3);
        center = slot(4);
        fill = slot(5);
        frame = slot(6);
        extra = slot(8);
    }

    vec2 frameSize() const { return {frame.x, frame.y}; }

    vec4 pictureA(vec2 p) const
    {
        if (p.x < 0 || p.y < 0 || p.x > 1 || p.y > 1)
            return vec4(0.0f);
        return t0.sample(p);
    }
    vec4 pictureB(vec2 p) const
    {
        if (p.x < 0 || p.y < 0 || p.x > 1 || p.y > 1)
            return vec4(0.0f);
        return t1.sample(p);
    }
    static float luma(vec3 c) { return dot(c, vec3(0.2126f, 0.7152f, 0.0722f)); }
    float gradientAt(vec2 p) const { return luma(t2.sample(p).rgb()); }

    static float hash(vec2 p)
    {
        vec3 p3 = fract(vec3(p.x, p.y, p.x) * 0.1031f);
        p3 = p3 + dot(p3, vec3(p3.y, p3.z, p3.x) + 33.33f);
        return fract((p3.x + p3.y) * p3.z);
    }

    vec2 toCanonical(vec2 p) const
    {
        if (direction.y > 0.5f) p.x = 1 - p.x;
        if (direction.z > 0.5f) p.y = 1 - p.y;
        if (direction.x > 0.5f) p = p.yx();
        return p;
    }
    vec2 fromCanonical(vec2 c) const
    {
        if (direction.x > 0.5f) c = c.yx();
        if (direction.z > 0.5f) c.y = 1 - c.y;
        if (direction.y > 0.5f) c.x = 1 - c.x;
        return c;
    }
    vec2 canonicalSize() const { return direction.x > 0.5f ? vec2(frame.y, frame.x) : vec2(frame.x, frame.y); }
    vec4 canonicalA(vec2 c) const { return pictureA(fromCanonical(c)); }
    vec4 canonicalB(vec2 c) const { return pictureB(fromCanonical(c)); }

    static float arcDistance(float r, float angle) { return angle < PI * 0.5f ? r * std::sin(angle) : r; }
    static float boxDistance(vec2 q, vec2 extent)
    {
        const vec2 d = abs(q) - extent;
        return length(max(d, vec2(0.0f))) + lesser(greater(d.x, d.y), 0.0f);
    }

    static float cellOrder(int kind, float i, float j, float cols, float rows)
    {
        if (kind == 16)
            return hash(vec2(i, j) + 0.5f);
        if (kind == 17)
            return j / rows * 0.7f + hash(vec2(i, j) + 0.5f) * 0.3f;
        if (kind == 21) {
            const float index = j * cols + (mod(j, 2.0f) < 0.5f ? i : cols - 1 - i);
            return (index + 0.5f) / (cols * rows);
        }
        const float k = lesser(lesser(i, j), lesser(cols - 1 - i, rows - 1 - j));
        const float before = cols * rows - (cols - 2 * k) * (rows - 2 * k);
        const float w = cols - 2 * k, h = rows - 2 * k;
        const float x = i - k, y = j - k;
        float along;
        if (h < 1.5f) along = x;
        else if (w < 1.5f) along = y;
        else if (y < 0.5f) along = x;
        else if (x > w - 1.5f) along = (w - 1) + y;
        else if (y > h - 1.5f) along = (w - 1) + (h - 1) + (w - 1 - x);
        else along = 2 * (w - 1) + (h - 1) + (h - 1 - y);
        return (before + along + 0.5f) / (cols * rows);
    }

    float maskDistance(int kind, vec2 p, float t) const
    {
        const vec2 size = frameSize();
        const vec2 P = p * size;
        const vec2 C = vec2(center.x, center.y) * size;
        const vec2 reach = max(C, size - C);
        if (kind == 1) {
            const int index = int(direction.w + 0.5f);
            const float r = 0.7071068f;
            const vec2 u = index == 0 ? vec2(1, 0) : index == 1 ? vec2(-1, 0) : index == 2 ? vec2(0, 1)
                         : index == 3 ? vec2(0, -1) : index == 4 ? vec2(r, r) : index == 5 ? vec2(-r, r)
                         : index == 6 ? vec2(r, -r) : vec2(-r, -r);
            const float s0 = 0, s1 = dot(vec2(size.x, 0), u), s2 = dot(vec2(0, size.y), u), s3 = dot(size, u);
            const float lo = lesser(lesser(s0, s1), lesser(s2, s3)), hi = greater(greater(s0, s1), greater(s2, s3));
            return dot(P, u) - (lo + t * (hi - lo));
        }
        if (kind == 3)
            return length(P - C) - t * length(reach);
        if (kind == 4)
            return boxDistance(P - C, reach * t);
        if (kind == 6) {
            const vec2 arm = reach * lesser(2 * t, 1.0f), thick = reach * (t * t);
            return lesser(boxDistance(P - C, vec2(arm.x, thick.y)), boxDistance(P - C, vec2(thick.x, arm.y)));
        }
        if (kind == 7) {
            const vec2 h = max(reach * (2 * t), vec2(0.001f));
            const vec2 q = abs(P - C);
            return (q.x / h.x + q.y / h.y - 1) * (h.x * h.y / length(h));
        }
        if (kind == 5 || kind == 14 || kind == 20) {
            const vec2 v = P - C;
            const float r = length(v);
            float a = std::atan2(v.x, -v.y);
            if (kind == 20) {
                const float diff = std::fabs(a) - t * PI;
                return sign(diff) * arcDistance(r, std::fabs(diff));
            }
            a = a < 0 ? a + 2 * PI : a;
            const float segment = kind == 14 ? 2 * PI / greater(shape.x, 1.0f) : 2 * PI;
            const float local = mod(a, segment);
            const float sweep = t * segment;
            if (local <= sweep)
                return -arcDistance(r, lesser(local, sweep - local));
            return arcDistance(r, lesser(local - sweep, segment - local));
        }

        const vec2 cs = canonicalSize();
        const vec2 c = toCanonical(p);
        const vec2 Q = c * cs;
        if (kind == 2)
            return std::fabs(Q.x - cs.x * 0.5f) - t * cs.x * 0.5f;
        if (kind == 15) {
            const float diff = std::atan2(Q.y, greater(Q.x, 0.0001f)) - t * PI * 0.5f;
            return sign(diff) * arcDistance(length(Q), std::fabs(diff));
        }
        if (kind == 12) {
            const vec2 q = Q - cs * t;
            return length(max(q, vec2(0.0f))) + lesser(greater(q.x, q.y), 0.0f);
        }
        if (kind == 8) {
            const float band = std::floor(c.y * greater(shape.x, 1.0f));
            return mod(band, 2.0f) < 0.5f ? Q.x - t * cs.x : (cs.x - Q.x) - t * cs.x;
        }
        if (kind == 19) {
            const float bandHeight = cs.y / greater(shape.x, 1.0f);
            return mod(Q.y, bandHeight) - t * (bandHeight + 2) + 1;
        }
        if (kind == 9 || kind == 10) {
            const vec2 slices = max(vec2(shape.x, shape.y), vec2(1.0f));
            const vec2 cell = cs / slices;
            const vec2 index = min(floor(Q / cell), slices - 1.0f);
            const float parity = mod(index.x + index.y, 2.0f);
            const vec2 local = Q - index * cell;
            const float share = clamp(2 * t - parity, 0.0f, 1.0f);
            if (kind == 9)
                return local.x - (2 * t - parity) * cell.x;
            return boxDistance(local - cell * 0.5f, (cell * 0.5f + 4.0f) * share);
        }
        if (kind == 16 || kind == 17 || kind == 18 || kind == 21) {
            const vec2 grid = max(floor(vec2(shape.x, shape.y) + 0.5f), vec2(1.0f));
            const vec2 cell = cs / grid;
            const vec2 index = clamp(floor(Q / cell), vec2(0.0f), grid - 1.0f);
            const bool shown = cellOrder(kind, index.x, index.y, grid.x, grid.y) < t;
            float nearest = BIG;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const vec2 other = index + vec2(float(di), float(dj));
                    if ((di == 0 && dj == 0) || other.x < 0 || other.y < 0 || other.x > grid.x - 1 || other.y > grid.y - 1)
                        continue;
                    if ((cellOrder(kind, other.x, other.y, grid.x, grid.y) < t) != shown)
                        nearest = lesser(nearest, boxDistance(Q - (other + 0.5f) * cell, cell * 0.5f));
                }
            return shown ? -nearest : nearest;
        }
        if (kind == 13) {
            float best = BIG;
            const float diagonal = length(cs);
            for (int k = 0; k < 24; ++k) {
                const float fk = float(k);
                const vec2 at = vec2(hash(vec2(fk, 1.5f)), hash(vec2(fk, 7.25f))) * cs;
                const float start = hash(vec2(fk, 13.75f)) * 0.55f;
                const float grow = clamp((t - start) / (1 - start), 0.0f, 1.0f);
                const float radius = std::pow(grow, 3.0f) * diagonal * 0.7f;
                const vec2 v = Q - at;
                const float a = std::atan2(v.y, v.x);
                const float phase = hash(vec2(fk, 3.5f)) * 6.2831853f;
                const float ragged = 1 + 0.09f * (std::sin(5 * a + phase) + std::sin(9 * a + 2 * phase));
                best = lesser(best, length(v) - radius * ragged);
            }
            return best;
        }
        return -BIG;
    }

    static float coverAt(float pixels, float aa)
    {
        return aa > 0 ? clamp(0.5f + pixels / aa, 0.0f, 1.0f) : (pixels >= 0 ? 1.0f : 0.0f);
    }

    vec4 page(int kind, vec2 p, float t) const
    {
        const vec2 cs = canonicalSize();
        const vec2 c = toCanonical(p);
        const float aspect = cs.x / cs.y;
        const vec2 P(c.x * aspect, c.y);
        const vec2 n = normalize(vec2(aspect, 1));
        const float R = 0.12f;
        const float reach = t * (length(vec2(aspect, 1)) + R + 4 / cs.y);
        const float x = dot(P, n);
        const float start = x + greater(-P.x / n.x, -P.y / n.y);
        const float aa = timing.w;
        const float rim = coverAt((x - (reach - R)) * cs.y, aa);
        const float theta = std::asin(clamp((reach - x) / R, 0.0f, 1.0f));
        vec4 color = canonicalB(c);
        const float lower = x >= reach ? x : reach - R * theta;
        vec2 q = P + n * (lower - x);
        float cover = x >= reach ? 1.0f : rim * coverAt((lower - start) * cs.y, aa);
        color = mix(color, canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(0.7f + 0.3f * std::cos(theta)), 1), cover);
        const float upper = x >= reach ? 2 * reach - PI * R - x : reach - R * (PI - theta);
        q = P + n * (upper - x);
        cover = rim * coverAt((upper - start) * cs.y, aa);
        const float shade = x >= reach ? 0.0f : std::sin(theta);
        const vec4 back = kind == 22 ? vec4(vec3(mix(0.93f, 0.68f, shade)), 1)
                                     : canonicalA(vec2(q.x / aspect, q.y)) * vec4(vec3(mix(0.92f, 0.7f, shade)), 1);
        return mix(color, back, cover);
    }

    vec4 pushAt(vec2 c, float t) const
    {
        const float x = c.x + t;
        return x < 1 ? canonicalA(vec2(x, c.y)) : canonicalB(vec2(x - 1, c.y));
    }

    vec4 motion(int kind, vec2 p, float t) const
    {
        const vec2 c = toCanonical(p);
        const vec2 cs = canonicalSize();
        if (kind == 30)
            return pushAt(c, t);
        if (kind == 31)
            return c.x >= 1 - t ? canonicalB(vec2(c.x - 1 + t, c.y)) : canonicalA(c);
        if (kind == 32) {
            const bool fromLeft = mod(std::floor(c.y * greater(shape.x, 1.0f)), 2.0f) > 0.5f;
            if (fromLeft)
                return c.x <= t ? canonicalB(vec2(c.x + 1 - t, c.y)) : canonicalA(c);
            return c.x >= 1 - t ? canonicalB(vec2(c.x - 1 + t, c.y)) : canonicalA(c);
        }
        if (kind == 33) {
            if (c.x < 0.5f - t * 0.5f) return canonicalA(vec2(c.x + t * 0.5f, c.y));
            if (c.x > 0.5f + t * 0.5f) return canonicalA(vec2(c.x - t * 0.5f, c.y));
            return canonicalB(c);
        }
        if (kind == 34) {
            const vec2 shift = vec2(c.x < 0.5f ? -0.5f : 0.5f, c.y < 0.5f ? -0.5f : 0.5f) * t;
            const vec2 from = c - shift;
            if ((from.x < 0.5f) == (c.x < 0.5f) && (from.y < 0.5f) == (c.y < 0.5f))
                return canonicalA(from);
            return canonicalB(c);
        }
        if (kind == 35) {
            const float eased = t * t * (3 - 2 * t);
            const float smear = 0.18f * 6 * t * (1 - t);
            vec4 sum(0.0f);
            for (int k = 0; k < 13; ++k) {
                const float x = clamp(c.x + smear * (float(k) / 12 - 0.5f), 0.0f, 1.0f);
                sum = sum + pushAt(vec2(x, c.y), eased);
            }
            return sum / 13.0f;
        }
        const float aspect = cs.x / cs.y;
        const float distance = 2.5f;
        const vec3 eye(0, 0, -distance);
        const vec3 ray((c.x - 0.5f) * aspect, c.y - 0.5f, distance);
        if (kind == 36) {
            const float h = aspect * 0.5f;
            const float angle = t * PI * 0.5f;
            const float ca = std::cos(angle), sa = std::sin(angle);
            const vec3 o = eye - vec3(0, 0, h * (ca + sa));
            const vec3 lo(o.x * ca - o.z * sa, o.y, o.x * sa + o.z * ca);
            const vec3 ld(ray.x * ca - ray.z * sa, ray.y, ray.x * sa + ray.z * ca);
            float best = BIG;
            vec4 color(0.0f);
            if (std::fabs(ld.z) > 0.00001f) {
                const float s = (-h - lo.z) / ld.z;
                const vec3 hit = lo + ld * s;
                if (s > 0 && std::fabs(hit.x) <= h && std::fabs(hit.y) <= 0.5f) {
                    best = s;
                    color = canonicalA(vec2((hit.x + h) / aspect, hit.y + 0.5f)) * vec4(vec3(1 - 0.3f * sa), 1);
                }
            }
            if (std::fabs(ld.x) > 0.00001f) {
                const float s = (h - lo.x) / ld.x;
                const vec3 hit = lo + ld * s;
                if (s > 0 && s < best && std::fabs(hit.z) <= h && std::fabs(hit.y) <= 0.5f)
                    color = canonicalB(vec2((hit.z + h) / aspect, hit.y + 0.5f)) * vec4(vec3(1 - 0.3f * ca), 1);
            }
            return color;
        }
        const float bands = greater(std::floor(shape.x + 0.5f), 1.0f);
        const float angle = t * PI;
        const bool back = angle > PI * 0.5f;
        const float turn = back ? angle - PI : angle;
        const float ct = std::cos(turn), st = std::sin(turn);
        const vec3 normal(-st, 0, ct);
        const float halfWidth = aspect / (2 * bands);
        const float own = clamp(std::floor(c.x * bands), 0.0f, bands - 1);
        float best = BIG;
        vec4 color(fill.rgb() * fill.w, fill.w);
        for (int k = -1; k <= 1; ++k) {
            const float band = own + float(k);
            if (band < 0 || band > bands - 1)
                continue;
            const float middle = ((band + 0.5f) / bands - 0.5f) * aspect;
            const float facing = dot(normal, ray);
            if (std::fabs(facing) < 0.00001f)
                continue;
            const float s = dot(normal, vec3(middle, 0, distance)) / facing;
            const vec3 hit = eye + ray * s;
            const float u = (hit.x - middle) * ct + hit.z * st;
            if (s > 0 && s < best && std::fabs(u) <= halfWidth && std::fabs(hit.y) <= 0.5f) {
                best = s;
                const vec2 at((middle + u) / aspect + 0.5f, hit.y + 0.5f);
                color = back ? canonicalB(at) : canonicalA(at);
            }
        }
        return color;
    }

    static vec3 sphereAt(vec2 p)
    {
        const float lon = (p.x - 0.5f) * 2 * PI, lat = (0.5f - p.y) * PI;
        return {std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
    }
    static vec2 equirectAt(vec3 d)
    {
        return {std::atan2(d.x, d.z) / (2 * PI) + 0.5f, 0.5f - std::asin(clamp(d.y, -1.0f, 1.0f)) / PI};
    }
    vec4 wrapA(vec2 p) const { return pictureA(vec2(fract(p.x), clamp(p.y, 0.0f, 1.0f))); }
    vec4 wrapB(vec2 p) const { return pictureB(vec2(fract(p.x), clamp(p.y, 0.0f, 1.0f))); }
    static vec3 hue(float h)
    {
        return clamp(abs(fract(vec3(h) + vec3(0, 2.0f / 3, 1.0f / 3)) * 6.0f + -3.0f) + -1.0f, 0.0f, 1.0f);
    }
    static vec4 addLight(vec4 base, vec3 light)
    {
        const vec3 rgb = min(base.rgb() + light, vec3(1.0f));
        return vec4(rgb, greater(base.w, greater(rgb.x, greater(rgb.y, rgb.z))));
    }
    vec2 mobius(vec3 d, vec3 middle, float apart, float s, float way) const
    {
        const float zoom = 1 + 4 * s * s;
        const float twist = way * shape.x * PI / 180 * s;
        if (apart <= 0.0001f)
            return equirectAt(middle);
        vec3 side = normalize(d - middle * std::cos(apart));
        side = side * std::cos(twist) + cross(middle, side) * std::sin(twist);
        const float a = apart / zoom;
        return equirectAt(middle * std::cos(a) + side * std::sin(a));
    }

    vec4 immersive(int kind, vec2 p, float t) const
    {
        const vec3 d = sphereAt(p);
        const vec3 middle = sphereAt(vec2(center.x, center.y));
        const float apart = std::acos(clamp(dot(d, middle), -1.0f, 1.0f));
        const float blend = smoothstep(0.25f, 0.75f, t);
        if (kind == 50) {
            const float feather = shape.x * PI / 180;
            const float edge = t * (PI + feather);
            const float cover = feather > 0 ? clamp((edge - apart) / feather, 0.0f, 1.0f) : (apart < edge ? 1.0f : 0.0f);
            return mix(pictureA(p), pictureB(p), cover);
        }
        if (kind == 51) {
            const vec4 a = pictureA(p);
            float g = a.w > 0 ? luma(a.rgb() / a.w) : 0;
            if (shape.y > 0.5f) g = 1 - g;
            const float soft = shape.x;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - g) / soft, 0.0f, 1.0f) : (g < t ? 1.0f : 0.0f);
            return mix(a, pictureB(p), cover);
        }
        if (kind == 52) {
            const vec2 grid = max(floor(vec2(shape.x, shape.y) + 0.5f), vec2(1.0f));
            const vec2 index = clamp(floor(p * grid), vec2(0.0f), grid - 1.0f);
            const float order = hash(index + 0.5f);
            const float soft = shape.z;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - order) / soft, 0.0f, 1.0f) : (order < t ? 1.0f : 0.0f);
            return mix(pictureA(p), pictureB(p), cover);
        }
        const vec4 base = mix(pictureA(p), pictureB(p), blend);
        const float swell = std::sin(PI * t) * shape.x;
        if (kind == 53 || kind == 54) {
            const float f1 = 0.5f + 0.5f * std::sin(dot(d, vec3(3.1f, 1.7f, -2.3f)) * 2 + t * 4);
            const float f2 = 0.5f + 0.5f * std::sin(dot(d, vec3(-1.3f, 2.9f, 1.1f)) * 3 - t * 3);
            const float f = f1 * f2;
            const vec3 tint = kind == 53 ? hue(fract(f1 * 0.7f + t * 0.5f + dot(d, vec3(0.2f, 0.3f, 0.1f))))
                                         : mix(vec3(1.0f, 0.42f, 0.08f), vec3(1.0f, 0.85f, 0.5f), f2);
            return addLight(base, tint * (std::pow(f, 1.5f) * swell));
        }
        if (kind == 55) {
            const vec3 up = std::fabs(middle.y) < 0.99f ? vec3(0, 1, 0) : vec3(1, 0, 0);
            const vec3 e1 = normalize(cross(up, middle));
            const vec3 e2 = cross(middle, e1);
            const float around = std::atan2(dot(d, e2), dot(d, e1));
            const float rays = std::pow(std::fabs(std::sin(around * greater(std::floor(shape.y + 0.5f), 1.0f) * 0.5f)), 6.0f);
            const float glow = std::exp(-apart * 1.5f);
            return addLight(base, vec3(1.0f, 0.95f, 0.85f) * ((rays * 0.7f + 0.3f) * glow * swell * 1.5f));
        }
        if (kind == 56) {
            const vec2 from = mobius(d, middle, apart, t, 1), to = mobius(d, middle, apart, 1 - t, -1);
            return mix(wrapA(from), wrapB(to), blend);
        }
        const float radius = shape.x * std::sin(PI * t);
        vec4 a(0.0f), b(0.0f);
        for (int k = 0; k < 16; ++k) {
            const float r = std::sqrt((float(k) + 0.5f) / 16) * radius;
            const float angle = float(k) * 2.39996323f;
            const vec2 at = p + vec2(std::cos(angle) * r / frame.x, std::sin(angle) * r / frame.y);
            a = a + wrapA(at);
            b = b + wrapB(at);
        }
        return mix(a / 16.0f, b / 16.0f, blend);
    }

    vec4 dissolve(int kind, vec2 p, float t) const
    {
        const vec4 a = pictureA(p), b = pictureB(p);
        const float wa = clamp(2 * (1 - t), 0.0f, 1.0f), wb = clamp(2 * t, 0.0f, 1.0f);
        if (kind == 40)
            return max(a * wa, b * wb);
        if (kind == 41)
            return min(a * wa + b * wb, vec4(1.0f));
        if (kind == 43) {
            const vec2 aspect(frame.x / greater(frame.y, 1.0f), 1.0f);
            const vec2 c(center.x, center.y);
            const float reach = length(max(c, vec2(1.0f, 1.0f) - c) * aspect);
            float d = clamp(length((p - c) * aspect) / greater(reach, 1e-4f), 0.0f, 1.0f);
            if (timing.z > 0.5f) d = 1 - d;
            return mix(a, b, clamp(t * (1 + shape.x) - d * shape.x, 0.0f, 1.0f));
        }
        const vec3 la = a.w > 0 ? pow(a.rgb() / a.w, 2.2f) * a.w : vec3(0.0f);
        const vec3 lb = b.w > 0 ? pow(b.rgb() / b.w, 2.2f) * b.w : vec3(0.0f);
        const float alpha = mix(a.w, b.w, t);
        const vec3 mixed = mix(la, lb, t);
        return alpha > 0 ? vec4(pow(mixed / alpha, 1 / 2.2f) * alpha, alpha) : vec4(0.0f);
    }

    // The modern transitions, the same lines the GPU runs.
#define MT_CONST const
#include "shaders/transition_modern.glsl"
#undef MT_CONST

    vec4 main(vec2 p) const
    {
        const int kind = int(timing.x + 0.5f);
        const float t = clamp(timing.y, 0.0f, 1.0f);
        if (kind >= 60)
            return modern(kind, p, t);
        if (kind >= 50)
            return immersive(kind, p, t);
        if (kind >= 40)
            return dissolve(kind, p, t);
        if (kind >= 30)
            return motion(kind, p, t);
        if (kind == 22 || kind == 23)
            return page(kind, p, t);
        const vec4 a = pictureA(p), b = pictureB(p);
        if (kind == 11) {
            const vec2 c = toCanonical(p);
            float g = center.z > 0.5f ? gradientAt(p) : (c.x + c.y) * 0.5f;
            if (timing.z > 0.5f) g = 1 - g;
            const float soft = shape.x;
            const float cover = soft > 0 ? clamp((t * (1 + soft) - g) / soft, 0.0f, 1.0f) : (g < t ? 1.0f : 0.0f);
            return mix(a, b, cover);
        }
        const bool reverse = timing.z > 0.5f;
        float d = maskDistance(kind, p, reverse ? 1 - t : t);
        if (reverse) d = -d;
        const float aa = timing.w;
        const float cover = aa > 0 ? clamp(0.5f - d / aa, 0.0f, 1.0f) : (d < 0 ? 1.0f : 0.0f);
        vec4 color = a;
        const float border = shape.w;
        if (border > 0) {
            const float edge = aa > 0 ? clamp(0.5f - (d - border) / aa, 0.0f, 1.0f) : (d < border ? 1.0f : 0.0f);
            color = mix(color, vec4(borderColor.rgb() * borderColor.w, borderColor.w), edge);
        }
        return mix(color, b, cover);
    }
};

}

QImage render(const QImage &from, const QImage &to, const Params &params, QSizeF sequence)
{
    const QSize size = from.size();
    const QImage a = from.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage b = to.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // The gradient picture converted once per picture (every frame of the
    // transition converted it again).
    thread_local qint64 gradientKey = 0;
    thread_local QImage gradientConverted;
    if (!params.gradient.isNull() && params.gradient.cacheKey() != gradientKey) {
        gradientKey = params.gradient.cacheKey();
        gradientConverted = params.gradient.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    }
    const QImage g = params.gradient.isNull() ? QImage() : gradientConverted;
    const Packed packed = pack(params, sequence, QSizeF(size));
    const Shader shader(packed, a, b, g);
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    const float w = float(size.width()), h = float(size.height());
    uchar *const bits = out.bits();
    const qsizetype stride = out.bytesPerLine();
    // Bands of rows on the pixel pool (one task per row over a fresh index
    // list before), rounding by adding a half (lround is a call per channel).
    parallelFor(size.height(), qint64(size.width()) * size.height() * 4, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(bits + y * stride);
            for (int x = 0; x < size.width(); ++x) {
                vec4 c = shader.main(vec2((x + 0.5f) / w, (y + 0.5f) / h));
                const float alpha = clamp(c.w, 0.0f, 1.0f);
                auto channel = [&](float v) { return int(clamp(lesser(v, alpha), 0.0f, 1.0f) * 255 + 0.5f); };
                line[x] = qRgba(channel(c.x), channel(c.y), channel(c.z), int(alpha * 255 + 0.5f));
            }
        }
    });
    return out;
}

QImage letterPicture(const QString &letter, const QColor &ground, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(ground);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    QFont font;
    font.setBold(true);
    font.setPixelSize(qMax(8, size.height() * 2 / 3));
    p.setFont(font);
    p.setPen(QColor(255, 255, 255, 230));
    p.drawText(image.rect(), Qt::AlignCenter, letter);
    return image;
}

QImage preview(const QString &chosen, const QVariantMap &settings, double progress, const QImage &from, const QImage &to)
{
    const QString type = drawnType(chosen, settings);
    const double t = shapedProgress(type, settings, progress);
    const QImage a = from.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage b = to.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(a.size());
    if (twoSided(type))
        return render(a, b, paramsFor(type, settings, progress), QSizeF(a.size()));
    // The per-clip ones, as edgeState() draws them between two clips.
    QImage out(a.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::black);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    auto zoomed = [&](const QImage &image, double zoom, double opacity) {
        p.save();
        p.setOpacity(opacity);
        p.translate(a.width() / 2.0, a.height() / 2.0);
        p.scale(zoom, zoom);
        p.drawImage(QPointF(-a.width() / 2.0, -a.height() / 2.0), image);
        p.restore();
    };
    if (type == "dipBlack" || type == "dipWhite") {
        const QColor dip = type == "dipWhite" ? Qt::white : Qt::black;
        p.drawImage(0, 0, t < 0.5 ? a : b);
        p.setOpacity(t < 0.5 ? 2 * t : 2 * (1 - t));
        p.fillRect(out.rect(), dip);
    } else if (type == "crossZoom") {
        zoomed(a, 1 + 3 * t, 1);
        zoomed(b, 1 + 3 * (1 - t), qBound(0.0, (t - 0.4) / 0.2, 1.0));
    } else if (type == "morphCut") {
        const double eased = t * t * (3 - 2 * t), push = 1 + 0.04 * std::sin(t * M_PI);
        zoomed(a, push, 1);
        zoomed(b, push, eased);
    } else {
        // The plain mix, by hand: QPainter's opacity rounds differently
        // from one CPU's blending code to another's (NEON, SSE), and the
        // preview should read the same everywhere.
        p.end();
        const int w = int(std::lround(std::clamp(t, 0.0, 1.0) * 255));
        for (int y = 0; y < out.height(); ++y) {
            const uchar *pa = a.constScanLine(y), *pb = b.constScanLine(y);
            uchar *po = out.scanLine(y);
            for (int i = 0; i < out.width() * 4; ++i)
                po[i] = uchar((pa[i] * (255 - w) + pb[i] * w + 127) / 255);
        }
    }
    return out;
}

// ---- Pairing the clips ---------------------------------------------------------------

namespace {

struct Edge {
    bool active = false;
    bool neighbor = false;
    QString type;
    double progress = 0;
    QVariantMap settings;
};

// A clip's head (incoming) or tail (outgoing) transition at `frame`, when
// it's one drawn here; timed as edgeState() times the rest.
Edge edgeAt(const TimelineState &state, const Clip &clip, double frame, bool head)
{
    Edge e;
    const qint64 length = qMin(head ? clip.transIn : clip.transOut, clip.duration);
    if (length <= 0 || !clip.video)
        return e;
    const QString type = drawnType(head ? clip.transInType : clip.transOutType, head ? clip.transInSettings : clip.transOutSettings);
    if (!twoSided(type))
        return e;
    e.neighbor = head ? state.adjacentBefore(clip) != nullptr : state.adjacentAfter(clip) != nullptr;
    const double from = head ? (e.neighbor ? double(clip.start - transitionLead(clip, true)) : double(clip.start))
                             : (e.neighbor ? double(clip.end() - transitionLead(clip, false)) : double(clip.end() - length));
    if (frame < from || frame >= from + length)
        return e;
    e.active = true;
    e.type = type;
    e.progress = qBound(0.0, (frame - from + 0.5) / length, 1.0);
    e.settings = head ? clip.transInSettings : clip.transOutSettings;
    return e;
}

}

// Motion Tween's in-betweens: from the outgoing clip's Motion to the
// incoming one's, each read at its own side of the cut.
static QVariantMap withTween(const TimelineState &state, const Clip &a, const Clip &b, double frame, QVariantMap settings)
{
    struct Placement { double x = 0, y = 0, scale = 1, rotation = 0; };
    auto placement = [&](const Clip &clip) {
        Placement p;
        const Effect *motion = clip.effect("motion");
        if (!motion)
            return p;
        const double time = clip.sourceAt(qBound(double(clip.start), frame, double(clip.end() - 1)));
        p.x = motion->param("x", time);
        p.y = motion->param("y", time);
        p.scale = std::max(0.001, motion->param("scale", time) / 100);
        p.rotation = motion->param("rotation", time);
        return p;
    };
    const Placement from = placement(a), to = placement(b);
    const double w = std::max(1, state.width), h = std::max(1, state.height);
    settings.insert("tweenCx", (w / 2 + from.x) / w);
    settings.insert("tweenCy", (h / 2 + from.y) / h);
    settings.insert("tweenDx", (to.x - from.x) / h);
    settings.insert("tweenDy", (to.y - from.y) / h);
    settings.insert("tweenScale", std::log(to.scale / from.scale));
    settings.insert("tweenRotation", to.rotation - from.rotation);
    return settings;
}

void pairLayers(const TimelineState &state, double frame, const QVector<QPair<int, int>> &starts, FrameLayers *out)
{
    if (starts.isEmpty())
        return;
    QVector<Edge> heads, tails;
    bool any = false;
    for (const auto &[index, first] : starts) {
        Q_UNUSED(first)
        const Clip &clip = state.clips[index];
        heads.append(clip.enabled ? edgeAt(state, clip, frame, true) : Edge());
        tails.append(clip.enabled ? edgeAt(state, clip, frame, false) : Edge());
        any |= heads.last().active || tails.last().active;
    }
    if (!any)
        return;

    auto picture = [&](QVector<Layer> layers) {
        auto frameLayers = std::make_shared<FrameLayers>();
        frameLayers->layers = std::move(layers);
        frameLayers->width = state.width;
        frameLayers->height = state.height;
        frameLayers->frame = qint64(frame);
        frameLayers->transparent = true;
        return frameLayers;
    };
    auto transitionLayer = [&](QVector<Layer> from, QVector<Layer> to, const Edge &edge) {
        Layer layer;
        layer.kind = Layer::Transition;
        layer.size = QSizeF(state.width, state.height);
        layer.center = QPointF(state.width / 2.0, state.height / 2.0);
        layer.from = picture(std::move(from));
        layer.to = picture(std::move(to));
        layer.transition = paramsFor(edge.type, edge.settings, edge.progress);
        return layer;
    };

    const int base = starts.first().second;
    QVector<Layer> result;
    int previous = -1, previousStart = 0;
    for (int k = 0; k < starts.size(); ++k) {
        const Clip &clip = state.clips[starts[k].first];
        const int first = starts[k].second;
        const int last = k + 1 < starts.size() ? starts[k + 1].second : int(out->layers.size());
        QVector<Layer> own = out->layers.mid(first, last - first);
        int ownStart = int(result.size());
        if (heads[k].active) {
            QVector<Layer> from;
            const Clip *before = heads[k].neighbor ? state.adjacentBefore(clip) : nullptr;
            if (before && heads[k].type == QLatin1String("motionTween"))
                heads[k].settings = withTween(state, *before, clip, frame, heads[k].settings);
            if (before && previous >= 0 && state.clips[previous].id == before->id) {
                from = result.mid(previousStart);
                result.resize(previousStart);
                ownStart = previousStart;
            }
            result.append(transitionLayer(std::move(from), std::move(own), heads[k]));
        } else {
            result += own;
        }
        if (tails[k].active && !tails[k].neighbor) {
            // A free end: the transition runs into whatever is below.
            QVector<Layer> from = result.mid(ownStart);
            result.resize(ownStart);
            result.append(transitionLayer(std::move(from), {}, tails[k]));
        }
        previous = starts[k].first;
        previousStart = ownStart;
    }
    out->layers.resize(base);
    out->layers += result;
}

}

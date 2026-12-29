// Built-in presets for all audio effects: the Presets menus in Clip/Track Fx
// Editor, Audio Track Mixer slots, and Effect Controls, matching Premiere Pro
// and Audition's factory preset sets across every effect.
#include "audiopresets.h"

#include <QHash>
#include <QStringList>
#include <array>
#include <cmath>

namespace audiopresets {

namespace {

using Values = QVariantMap;
struct Preset {
    const char *name;
    Values values;
};

QHash<QString, QVector<Preset>> build()
{
    QHash<QString, QVector<Preset>> p;

    // ---- Multiband Compressor (Premiere Pro & Audition presets) ------------------------
    auto mb = [](double low, double mid, double high, std::array<double, 4> thresh, std::array<double, 4> ratio,
                 std::array<double, 4> gain, double limit, double output, double margin = -0.1, bool brickwall = true) {
        Values v{{"low", low}, {"mid", mid}, {"high", high}, {"limitThresh", limit}, {"margin", margin},
                 {"output", output}, {"limitBypass", 0}, {"brickwall", brickwall ? 1 : 0}};
        for (int b = 0; b < 4; ++b) {
            v.insert(QStringLiteral("thresh%1").arg(b + 1), thresh[size_t(b)]);
            v.insert(QStringLiteral("ratio%1").arg(b + 1), ratio[size_t(b)]);
            v.insert(QStringLiteral("gain%1").arg(b + 1), gain[size_t(b)]);
            v.insert(QStringLiteral("attack%1").arg(b + 1), 1.0);
            v.insert(QStringLiteral("release%1").arg(b + 1), 100.0);
            v.insert(QStringLiteral("solo%1").arg(b + 1), 0);
            v.insert(QStringLiteral("bypass%1").arg(b + 1), 0);
        }
        return v;
    };
    p["multiband"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast"), mb(137, 1147, 6910, {-20.2, -17.6, -24.8, -25.0}, {3, 2, 2, 3}, {1, 0, 1, 3}, -10, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Classical Master"), mb(120, 1000, 6000, {-18, -18, -18, -20}, {1.5, 1.5, 1.5, 1.5}, {1, 0.5, 0.5, 1}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "De-mud"), mb(200, 700, 5000, {-20, -30, -20, -20}, {1.5, 4, 1.5, 1.5}, {0, -1, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Enhance Highs"), mb(120, 1000, 5000, {-20, -20, -24, -26}, {1.5, 1.5, 2.5, 3}, {0, 0, 2, 4}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Enhance Lows"), mb(150, 1000, 5000, {-26, -22, -20, -20}, {3, 2, 1.5, 1.5}, {4, 1, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hip Hop Master"), mb(90, 700, 5000, {-28, -22, -20, -22}, {4, 3, 2, 2.5}, {5, 1.5, 1, 1.5}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Improve Clarity"), mb(180, 1600, 6500, {-24, -22, -24, -26}, {2.5, 2, 2.5, 2.5}, {-1, 0, 2.5, 2}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Internet Delivery"), mb(120, 1000, 5500, {-22, -20, -20, -22}, {3, 2.5, 2.5, 3}, {2, 1.5, 1.5, 2}, -1, 0, -1.0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Voice"), mb(120, 1500, 6000, {-28, -24, -24, -28}, {3, 3, 3, 3}, {0, 3, 2, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pop Master"), mb(120, 900, 6000, {-22, -20, -20, -22}, {2.5, 2, 2, 2.5}, {2, 1, 1, 2}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rap Master"), mb(100, 800, 5000, {-26, -22, -20, -22}, {4, 2.5, 2, 2.5}, {4, 1.5, 1, 1.5}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rock Master"), mb(120, 1000, 5000, {-22, -22, -22, -22}, {3, 3, 3, 3}, {2, 2, 2, 2}, -0.5, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tame Highs"), mb(120, 1000, 6000, {-20, -20, -20, -32}, {1.2, 1.2, 1.5, 5}, {0, 0, 0, -2}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tame Sibilance"), mb(120, 1000, 5500, {-20, -20, -20, -34}, {1, 1, 1, 6}, {0, 0, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tighten Low End"), mb(120, 1000, 5000, {-28, -20, -20, -20}, {6, 1.5, 1.5, 1.5}, {2, 0, 0, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Clarity"), mb(180, 2500, 7000, {-30, -22, -24, -28}, {4, 2.5, 2, 3}, {-3, 2, 3, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice/Dialogue"), mb(150, 1200, 5000, {-30, -24, -22, -26}, {4, 2.5, 2.5, 3}, {-2, 2, 2, 0}, -1, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voiceover"), mb(140, 1400, 6000, {-26, -22, -23, -27}, {3.5, 3, 2.5, 3}, {-1, 2.5, 2.5, 1}, -1, 1)},
    };

    // ---- Dynamics Processing -----------------------------------------------------------
    p["compressor"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast Limiter"), {{"threshold", -10}, {"ratio", 100}, {"knee", 0}, {"attack", 0.5}, {"release", 100}, {"makeup", 6}, {"autoMakeup", 0}, {"detect", 1}, {"lookahead", 5}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Glue"), {{"threshold", -18}, {"ratio", 1.5}, {"knee", 12}, {"attack", 30}, {"release", 300}, {"autoMakeup", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Squash"), {{"threshold", -36}, {"ratio", 10}, {"knee", 3}, {"attack", 1}, {"release", 80}, {"autoMakeup", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Parallel Punch"), {{"threshold", -40}, {"ratio", 8}, {"knee", 6}, {"attack", 5}, {"release", 120}, {"autoMakeup", 1}, {"mix", 40}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Voice"), {{"threshold", -22}, {"ratio", 3.5}, {"knee", 8}, {"attack", 4}, {"release", 160}, {"autoMakeup", 1}, {"detect", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Soft Limit -1 dB"), {{"threshold", -6}, {"ratio", 20}, {"knee", 6}, {"attack", 1}, {"release", 80}, {"makeup", 4}, {"autoMakeup", 0}, {"detect", 1}, {"lookahead", 4}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Leveler"), {{"threshold", -24}, {"ratio", 3}, {"knee", 10}, {"attack", 5}, {"release", 200}, {"autoMakeup", 1}, {"detect", 0}, {"mix", 100}}},
    };

    // ---- Dynamics (AutoGate, Compressor, Expander, Limiter, SoftClip) -----------------
    auto dyn = [](bool gate, bool comp, bool expand, bool limit, bool clip, Values more = {}) {
        Values v{{"gateOn", gate ? 1 : 0}, {"compOn", comp ? 1 : 0}, {"expOn", expand ? 1 : 0}, {"limOn", limit ? 1 : 0}, {"softClip", clip ? 1 : 0}};
        v.insert(more);
        return v;
    };
    p["dynamics"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "All Dynamics Active"),
         dyn(true, true, true, true, true, {{"gateThreshold", -45}, {"gateRange", -30}, {"compThreshold", -20}, {"compRatio", 3}, {"compAuto", 1},
                                             {"expThreshold", -40}, {"expRatio", 2}, {"limThreshold", -1}, {"limRelease", 50}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "AutoGate"),
         dyn(true, false, false, false, false, {{"gateThreshold", -30}, {"gateAttack", 1}, {"gateRelease", 200}, {"gateHold", 50}, {"gateRange", -96}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Expand"),
         dyn(false, false, true, false, false, {{"expThreshold", -30}, {"expRatio", 2}, {"expKnee", 6}, {"expRange", 24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hard Compression"),
         dyn(false, true, false, false, false, {{"compThreshold", -28}, {"compRatio", 8}, {"compAttack", 1}, {"compRelease", 100}, {"compAuto", 1}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hard Limiting"),
         dyn(false, false, false, true, false, {{"limThreshold", -6}, {"limRelease", 20}, {"limLookahead", 5}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limiting"),
         dyn(false, false, false, true, false, {{"limThreshold", -1}, {"limRelease", 50}, {"limLookahead", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Compression"),
         dyn(false, true, false, false, false, {{"compThreshold", -20}, {"compRatio", 4}, {"compAttack", 5}, {"compRelease", 100}, {"compAuto", 1}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Noise Gate"),
         dyn(true, false, false, false, false, {{"gateThreshold", -45}, {"gateAttack", 0.5}, {"gateRelease", 100}, {"gateHold", 20}, {"gateRange", -96}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Soft Clip"), dyn(false, false, false, false, true)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Soft Compression"),
         dyn(false, true, false, false, false, {{"compThreshold", -15}, {"compRatio", 2}, {"compAttack", 10}, {"compRelease", 150}, {"compAuto", 1}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Compressor"),
         dyn(false, true, false, true, false, {{"compThreshold", -24}, {"compRatio", 4}, {"compAttack", 5}, {"compRelease", 120}, {"compAuto", 1}, {"limThreshold", -1}})},
    };

    // ---- Single-band Compressor (Full Premiere Pro & Audition presets) -----------------
    auto sb = [](double threshold, double ratio, double attack, double release, double output, double knee = 0, double rms = 0) {
        return Values{{"threshold", threshold}, {"ratio", ratio}, {"attack", attack}, {"release", release},
                      {"output", output}, {"knee", knee}, {"detector", rms}};
    };
    p["singleBand"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Blissful Bass"), sb(-22, 3, 30, 250, 4, 6, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Brickwall Limiter"), sb(-6, 30, 0, 50, 5)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast"), sb(-20, 4, 3, 150, 5, 6, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Generous Allowance"), sb(-12, 1.5, 20, 300, 1, 12, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Glue"), sb(-18, 2, 30, 200, 2, 10, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Guitar Charmer"), sb(-20, 3, 15, 150, 3, 6)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Kill The Mic"), sb(-34, 12, 0.5, 80, 10, 2, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Mastering"), sb(-14, 1.8, 25, 200, 2, 10, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Low-Mid Enhancer"), sb(-24, 2.5, 20, 200, 4, 8, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metal Face"), sb(-30, 8, 2, 80, 8, 2)},
        {QT_TRANSLATE_NOOP("AudioPresets", "More Punch"), sb(-18, 4, 30, 100, 4, 3)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pad Treatment"), sb(-26, 2, 80, 800, 4, 12, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pancake Batter"), sb(-36, 10, 1, 150, 10, 4)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Voice"), sb(-24, 3.5, 5, 180, 5, 8, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pop Vocal"), sb(-20, 4, 6, 120, 4, 6, 0)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Radio Leveler"), sb(-28, 6, 5, 400, 8, 6, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Attacker"), sb(-20, 4, 25, 120, 4, 4)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Booster"), sb(-22, 3, 8, 150, 6, 6)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Leveler"), sb(-26, 3, 5, 250, 6, 10, 1)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Over"), sb(-24, 4, 3, 180, 6, 8)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Thickener"), sb(-29.4, 4, 0, 200, 12)}, // Premiere's own values
    };

    // ---- Tube-modeled Compressor -------------------------------------------------------
    p["tubeCompressor"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Vocal"), {{"input", 3}, {"threshold", -22}, {"ratio", 3}, {"attack", 8}, {"release", 150}, {"output", 2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Tube Glue"), {{"input", 1.5}, {"threshold", -16}, {"ratio", 2}, {"attack", 20}, {"release", 250}, {"output", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Tube Drive"), {{"input", 8}, {"threshold", -28}, {"ratio", 6}, {"attack", 3}, {"release", 100}, {"output", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Warmth"), {{"input", 4}, {"threshold", -20}, {"ratio", 4}, {"attack", 15}, {"release", 220}, {"output", 2}}},
    };

    // ---- Hard Limiter (Full Premiere Pro presets) --------------------------------------
    p["limiter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast (-1 dB True Peak)"), {{"ceiling", -1}, {"inputBoost", 3}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy"), {{"ceiling", -0.1}, {"inputBoost", 9}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light"), {{"ceiling", -0.5}, {"inputBoost", 3}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -0.1 dB"), {{"ceiling", -0.1}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -1 dB (Streaming)"), {{"ceiling", -1}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -3 dB"), {{"ceiling", -3}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Limit to -6 dB"), {{"ceiling", -6}, {"inputBoost", 0}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loud Master (+6 dB)"), {{"ceiling", -1}, {"inputBoost", 6}, {"lookahead", 7}, {"release", 80}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium"), {{"ceiling", -0.2}, {"inputBoost", 6}, {"lookahead", 7}, {"release", 100}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Soft Limit, Makeup"), {{"ceiling", -3}, {"inputBoost", 0}, {"knee", 2}, {"hold", 1}, {"lookahead", 2}, {"release", 40}, {"truePeak", 0}, {"link", 1}, {"makeup", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Over (-3 dB)"), {{"ceiling", -3}, {"inputBoost", 4}, {"lookahead", 7}, {"release", 120}, {"truePeak", 1}, {"link", 1}, {"knee", 0}, {"makeup", 0}}},
    };

    // ---- Amplify -----------------------------------------------------------------------
    p["gain"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "3 dB Boost"), {{"gain", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "6 dB Boost"), {{"gain", 6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "10 dB Boost"), {{"gain", 10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "12 dB Boost"), {{"gain", 12}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "3 dB Cut"), {{"gain", -3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "6 dB Cut"), {{"gain", -6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "10 dB Cut"), {{"gain", -10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Unity (0 dB)"), {{"gain", 0}}},
    };

    // ---- DeNoise (Light Noise Reduction, Heavy, Hiss, Rumble, Podcast...) --------------
    p["denoise"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Noise Reduction"), {{"amount", 20}, {"focus", 0}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Moderate Noise Reduction"), {{"amount", 45}, {"focus", 0}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Noise Reduction"), {{"amount", 80}, {"focus", 0}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hiss Reduction"), {{"amount", 60}, {"focus", 4}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Hiss Reduction"), {{"amount", 25}, {"focus", 4}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rumble Reduction"), {{"amount", 60}, {"focus", 1}, {"noiseOnly", 0}, {"gain", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Room Cleanup"), {{"amount", 30}, {"focus", 3}, {"noiseOnly", 0}, {"gain", 0}}},
    };

    // ---- Adaptive Noise Reduction ------------------------------------------------------
    p["adaptiveNoise"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "DeNoise Light"), {{"reduce", 8}, {"noisiness", 20}, {"decay", 150}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "DeNoise Heavy"), {{"reduce", 24}, {"noisiness", 60}, {"decay", 250}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Hiss"), {{"reduce", 6}, {"noisiness", 20}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Noise"), {{"reduce", 24}, {"noisiness", 60}, {"decay", 250}}},
    };

    // ---- DeEsser (Full Premiere Pro presets) -------------------------------------------
    p["deesser"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Female DeEsser"), {{"threshold", -35}, {"frequency", 6800}, {"bandwidth", 3200}, {"reduction", 12}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Female Voice - Broadband"), {{"threshold", -35}, {"frequency", 6800}, {"bandwidth", 3200}, {"reduction", 10}, {"mode", 1}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Female Voice - Multiband"), {{"threshold", -35}, {"frequency", 6800}, {"bandwidth", 3200}, {"reduction", 12}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Harsh Sibilance"), {{"threshold", -42}, {"frequency", 6200}, {"bandwidth", 4000}, {"reduction", 18}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light DeEsser"), {{"threshold", -28}, {"frequency", 5500}, {"bandwidth", 2600}, {"reduction", 6}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Male DeEsser"), {{"threshold", -35}, {"frequency", 5000}, {"bandwidth", 3000}, {"reduction", 12}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Male Voice - Broadband"), {{"threshold", -35}, {"frequency", 5000}, {"bandwidth", 3000}, {"reduction", 10}, {"mode", 1}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Male Voice - Multiband"), {{"threshold", -35}, {"frequency", 5000}, {"bandwidth", 3000}, {"reduction", 12}, {"mode", 0}, {"listen", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Sibilance Reduction"), {{"threshold", -40}, {"frequency", 5600}, {"bandwidth", 3400}, {"reduction", 14}, {"mode", 0}, {"listen", 0}}},
    };

    // ---- Parametric Equalizer (ALL Premiere Pro presets + studio essentials) -----------
    auto eq = [](Values v) {
        Values base{
            {"master", 0}, {"hpOn", 0}, {"hpFrequency", 40}, {"hpSlope", 3},
            {"lowOn", 1}, {"lowFrequency", 40}, {"lowGain", 0}, {"lowQ", 0.71},
            {"band1", 1}, {"frequency1", 50}, {"gain1", 0}, {"q1", 2},
            {"band2", 1}, {"frequency2", 200}, {"gain2", 0}, {"q2", 2},
            {"band3", 1}, {"frequency3", 800}, {"gain3", 0}, {"q3", 2},
            {"band4", 1}, {"frequency4", 3200}, {"gain4", 0}, {"q4", 2},
            {"band5", 1}, {"frequency5", 12800}, {"gain5", 0}, {"q5", 2},
            {"highOn", 1}, {"highFrequency", 18000}, {"highGain", 0}, {"highQ", 0.71},
            {"lpOn", 0}, {"lpFrequency", 18000}, {"lpSlope", 3}
        };
        for (auto it = v.begin(); it != v.end(); ++it)
            base.insert(it.key(), it.value());
        return base;
    };
    p["parametricEq"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Acoustic Guitar"),
         eq({{"hpOn", 1}, {"hpFrequency", 80}, {"hpSlope", 2}, {"frequency1", 120}, {"gain1", 2.0}, {"q1", 1.2},
             {"frequency2", 320}, {"gain2", -3.0}, {"q2", 1.5}, {"frequency4", 3500}, {"gain4", 2.5}, {"q4", 1.0},
             {"highFrequency", 10000}, {"highGain", 3.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Beefy Snare"),
         eq({{"hpOn", 1}, {"hpFrequency", 70}, {"hpSlope", 2}, {"frequency1", 200}, {"gain1", 5.5}, {"q1", 1.4},
             {"frequency2", 600}, {"gain2", -3.5}, {"q2", 1.6}, {"frequency4", 4500}, {"gain4", 3.5}, {"q4", 1.2},
             {"highFrequency", 9000}, {"highGain", 2.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Full Reset"), eq({})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Generic Hi-Pass"),
         eq({{"hpOn", 1}, {"hpFrequency", 100}, {"hpSlope", 3}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Generic Low-Pass"),
         eq({{"lpOn", 1}, {"lpFrequency", 6000}, {"lpSlope", 3}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Guitar"),
         eq({{"hpOn", 1}, {"hpFrequency", 90}, {"hpSlope", 2}, {"lowFrequency", 110}, {"lowGain", 3.0},
             {"frequency2", 450}, {"gain2", -4.5}, {"q2", 1.2}, {"frequency4", 2800}, {"gain4", 4.0}, {"q4", 1.4},
             {"frequency5", 5500}, {"gain5", 2.5}, {"q5", 1.2}, {"lpOn", 1}, {"lpFrequency", 10000}, {"lpSlope", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Kick"),
         eq({{"hpOn", 1}, {"hpFrequency", 35}, {"hpSlope", 2}, {"frequency1", 60}, {"gain1", 5.0}, {"q1", 1.4},
             {"frequency2", 350}, {"gain2", -5.0}, {"q2", 1.5}, {"frequency4", 3500}, {"gain4", 4.0}, {"q4", 1.4}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loudness Maximizer"),
         eq({{"lowFrequency", 100}, {"lowGain", 5.5}, {"frequency3", 1000}, {"gain3", -2.0}, {"q3", 0.7},
             {"highFrequency", 8000}, {"highGain", 5.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Old Time Radio"),
         eq({{"hpOn", 1}, {"hpFrequency", 450}, {"hpSlope", 4}, {"lpOn", 1}, {"lpFrequency", 2600}, {"lpSlope", 4},
             {"frequency3", 1400}, {"gain3", 6.0}, {"q3", 1.2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rap Vocals"),
         eq({{"hpOn", 1}, {"hpFrequency", 90}, {"hpSlope", 3}, {"frequency1", 140}, {"gain1", 2.0}, {"q1", 1.2},
             {"frequency2", 380}, {"gain2", -3.0}, {"q2", 1.5}, {"frequency4", 3200}, {"gain4", 3.5}, {"q4", 1.1},
             {"frequency5", 8500}, {"gain5", 3.0}, {"q5", 1.0}, {"highFrequency", 12000}, {"highGain", 2.5}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Enhancer"),
         eq({{"hpOn", 1}, {"hpFrequency", 80}, {"hpSlope", 2}, {"lowFrequency", 120}, {"lowGain", 1.5},
             {"frequency2", 300}, {"gain2", -2.5}, {"q2", 1.4}, {"frequency4", 3200}, {"gain4", 3.5}, {"q4", 1.0},
             {"highFrequency", 10000}, {"highGain", 2.5}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Air"),
         eq({{"highFrequency", 12000}, {"highGain", 4.0}, {"highQ", 0.7}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"),
         eq({{"lowFrequency", 120}, {"lowGain", 6.0}, {"frequency1", 65}, {"gain1", 3.0}, {"q1", 1.2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Boxiness Cut"),
         eq({{"frequency3", 550}, {"gain3", -4.0}, {"q3", 2.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "De-Mud"),
         eq({{"frequency2", 320}, {"gain2", -5.0}, {"q2", 1.2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Low Cut"),
         eq({{"hpOn", 1}, {"hpFrequency", 100}, {"hpSlope", 2}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Voice"),
         eq({{"hpOn", 1}, {"hpFrequency", 85}, {"hpSlope", 3}, {"frequency1", 130}, {"gain1", 2.5}, {"q1", 1.1},
             {"frequency2", 340}, {"gain2", -3.0}, {"q2", 1.5}, {"frequency4", 3600}, {"gain4", 3.0}, {"q4", 1.0},
             {"highFrequency", 11000}, {"highGain", 2.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Remove Rumble"),
         eq({{"hpOn", 1}, {"hpFrequency", 65}, {"hpSlope", 5}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Telephone"),
         eq({{"hpOn", 1}, {"hpFrequency", 350}, {"hpSlope", 3}, {"lpOn", 1}, {"lpFrequency", 3400}, {"lpSlope", 3},
             {"frequency3", 1500}, {"gain3", 4.5}, {"q3", 1.0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Presence"),
         eq({{"hpOn", 1}, {"hpFrequency", 80}, {"frequency2", 300}, {"gain2", -2.0}, {"q2", 1.5},
             {"frequency4", 3500}, {"gain4", 3.0}, {"q4", 1.0}, {"highFrequency", 10000}, {"highGain", 2.0}})},
    };

    // ---- Bass & Treble & Bass/Treble ---------------------------------------------------
    p["bass"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Vocal Bass (+3 dB)"), {{"boost", 3}, {"frequency", 150}, {"warmth", 20}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Punchy Bass (+6 dB)"), {{"boost", 6}, {"frequency", 120}, {"warmth", 35}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Sub Bass (+8 dB)"), {{"boost", 8}, {"frequency", 85}, {"warmth", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Cinematic Rumble (+10 dB)"), {{"boost", 10}, {"frequency", 75}, {"warmth", 55}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Bass Boost (+4 dB)"), {{"boost", 4}, {"frequency", 160}, {"warmth", 10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tighten Low End (-4 dB)"), {{"boost", -4}, {"frequency", 140}, {"warmth", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Cut (-9 dB)"), {{"boost", -9}, {"frequency", 180}, {"warmth", 0}}},
    };
    p["treble"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Air & Sparkle (+4 dB)"), {{"boost", 4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bright Boost (+6 dB)"), {{"boost", 6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Roll-off (-3 dB)"), {{"boost", -3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dark / Muffled (-8 dB)"), {{"boost", -8}}},
    };
    p["bassTreble"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm & Bright"), {{"bass", 4}, {"treble", 3}, {"volume", 0}, {"link", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Bass Boost"), {{"bass", 7}, {"treble", 0}, {"volume", -1}, {"link", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Crisp Voice"), {{"bass", -2}, {"treble", 4}, {"volume", 0}, {"link", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loudness Smile"), {{"bass", 6}, {"treble", 5}, {"volume", -2}, {"link", 0}}},
    };

    // ---- Simple Parametric EQ, Highpass, Lowpass, Bandpass, Notch ----------------------
    p["eq"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), {{"low", 6}, {"lowFrequency", 120}, {"mid", 0}, {"high", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Presence"), {{"low", -2}, {"lowFrequency", 120}, {"mid", 4}, {"midFrequency", 3200}, {"midQ", 1.1}, {"high", 2}, {"highFrequency", 9000}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "De-mud"), {{"low", 0}, {"mid", -4}, {"midFrequency", 300}, {"midQ", 1.4}, {"high", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Voice"), {{"low", 3}, {"lowFrequency", 180}, {"mid", -1.5}, {"midFrequency", 2200}, {"midQ", 1.0}, {"high", -1}, {"highFrequency", 8000}}},
    };
    p["highpass"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Sub Rumble (60 Hz)"), {{"cutoff", 60}, {"slope", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Rumble (80 Hz)"), {{"cutoff", 80}, {"slope", 2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Clean Dialogue (100 Hz)"), {{"cutoff", 100}, {"slope", 2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Close Mic Voice (120 Hz)"), {{"cutoff", 120}, {"slope", 2}}},
    };
    p["lowpass"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Soften Hiss (10 kHz)"), {{"cutoff", 10000}, {"slope", 2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Roll-off (6 kHz)"), {{"cutoff", 6000}, {"slope", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Behind Wall / Muffled (800 Hz)"), {{"cutoff", 800}, {"slope", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Underwater (450 Hz)"), {{"cutoff", 450}, {"slope", 3}}},
    };
    p["bandpass"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Telephone"), {{"center", 1500}, {"q", 0.7}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Walkie-Talkie"), {{"center", 1800}, {"q", 1.4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Narrow 1 kHz"), {{"center", 1000}, {"q", 8}}},
    };
    p["simpleNotch"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "50 Hz Hum"), {{"center", 50}, {"q", 10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "60 Hz Hum"), {{"center", 60}, {"q", 10}}},
    };
    p["notch"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "50 Hz Hum and Harmonics"), {{"notch1", 1}, {"frequency1", 50}, {"notch2", 1}, {"frequency2", 100}, {"notch3", 1}, {"frequency3", 150}, {"notch4", 1}, {"frequency4", 200}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "60 Hz Hum and Harmonics"), {{"notch1", 1}, {"frequency1", 60}, {"notch2", 1}, {"frequency2", 120}, {"notch3", 1}, {"frequency3", 180}, {"notch4", 1}, {"frequency4", 240}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Camera Whine (1 kHz + 2 kHz)"), {{"notch1", 1}, {"frequency1", 1000}, {"notch2", 1}, {"frequency2", 2000}}},
    };

    // ---- Expander, Loudness Maximizer, Noise Gate --------------------------------------
    p["expander"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Tame Room Tone"), {{"threshold", -45}, {"ratio", 2}, {"knee", 6}, {"range", 12}, {"attack", 2}, {"release", 200}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dialogue Cleanup"), {{"threshold", -38}, {"ratio", 3}, {"knee", 6}, {"range", 20}, {"attack", 1}, {"release", 150}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Drum Bleed"), {{"threshold", -30}, {"ratio", 4}, {"knee", 3}, {"range", 30}, {"attack", 0.5}, {"release", 80}, {"detect", 1}}},
    };
    p["loudnessMaximizer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Master"), {{"threshold", -3}, {"ceiling", -1}, {"release", 200}, {"clip", 10}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Streaming Loud"), {{"threshold", -8}, {"ceiling", -1}, {"release", 120}, {"clip", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Broadcast Dialogue"), {{"threshold", -6}, {"ceiling", -2}, {"release", 250}, {"clip", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Brickwall Smash"), {{"threshold", -14}, {"ceiling", -0.3}, {"release", 60}, {"clip", 70}}},
    };
    p["noiseGate"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice"), {{"threshold", -45}, {"reduction", -18}, {"attack", 5}, {"hold", 120}, {"decay", 200}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tight Podcast Gate"), {{"threshold", -42}, {"reduction", -24}, {"attack", 3}, {"hold", 100}, {"decay", 180}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Drum"), {{"threshold", -30}, {"reduction", -60}, {"attack", 0.5}, {"hold", 20}, {"decay", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle Room Tone Dip"), {{"threshold", -50}, {"reduction", -8}, {"attack", 10}, {"hold", 200}, {"decay", 400}}},
    };

    // ---- Graphic EQ 10 / 20 / 30 -------------------------------------------------------
    auto g10 = [](std::array<double, 10> bands) {
        Values v;
        for (int b = 0; b < 10; ++b)
            v.insert(QStringLiteral("band%1").arg(b + 1), bands[size_t(b)]);
        return v;
    };
    p["graphicEq10"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Flat"), g10({0, 0, 0, 0, 0, 0, 0, 0, 0, 0})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), g10({6, 5, 4, 2, 0, 0, 0, 0, 0, 0})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Classical"), g10({4, 3, 2, 1, -1, -1, 0, 2, 3, 4})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Jazz"), g10({3, 2, 1, 2, -1, -1, 0, 1, 2, 3})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Mid Scoop"), g10({2, 1, 0, -2, -5, -5, -2, 0, 1, 2})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Pop"), g10({-1, 1, 3, 4, 3, 0, -1, -1, 1, 2})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Rock"), g10({5, 4, 3, 1, -1, -1, 1, 3, 4, 5})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Smiley"), g10({6, 4, 2, 0, -2, -2, 0, 2, 4, 6})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Speech"), g10({-6, -4, -1, 1, 3, 4, 4, 2, 0, -2})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Boost"), g10({0, 0, 0, 0, 0, 0, 2, 4, 5, 6})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Enhancer"), g10({-6, -3, 0, -2, 0, 1, 3, 4, 2, 1})},
    };
    p["graphicEq20"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Smiley"), {{"band1", 6}, {"band2", 5}, {"band3", 4}, {"band4", 2}, {"band8", -2}, {"band9", -3}, {"band10", -3}, {"band11", -2}, {"band15", 2}, {"band16", 3}, {"band17", 4}, {"band18", 5}, {"band19", 6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), {{"band1", 6}, {"band2", 6}, {"band3", 5}, {"band4", 4}, {"band5", 2}, {"band6", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Clarity"), {{"band1", -8}, {"band2", -6}, {"band3", -3}, {"band7", -2}, {"band8", -2}, {"band13", 3}, {"band14", 4}, {"band15", 3}, {"band17", 2}}},
    };
    p["graphicEq30"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Clarity"), {{"band4", -6}, {"band5", -4}, {"band10", -2}, {"band11", -2}, {"band21", 3}, {"band22", 3}, {"band23", 3}, {"band24", 2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), {{"band1", 5}, {"band2", 6}, {"band3", 6}, {"band4", 5}, {"band5", 4}, {"band6", 3}, {"band7", 2}}},
    };

    // ---- Vocal Enhancer, Mastering, Restoration, Special --------------------------------
    p["vocalEnhancer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Male"), {{"mode", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Female"), {{"mode", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Music"), {{"mode", 2}}},
    };
    p["mastering"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Bright Hype"), {{"lowGain", 1.5}, {"highGain", 3.5}, {"exciter", 30}, {"widener", 50}, {"maximizer", 65}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Club Master"), {{"lowGain", 3.5}, {"highGain", 2.0}, {"exciter", 25}, {"widener", 65}, {"maximizer", 75}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Loud and Clear"), {{"highGain", 2}, {"exciter", 20}, {"widener", 60}, {"maximizer", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Podcast Master"), {{"lowGain", 1}, {"highGain", 2}, {"exciter", 10}, {"widener", 0}, {"maximizer", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Clarity"), {{"highGain", 1.5}, {"exciter", 12}, {"widener", 25}, {"maximizer", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Master"), {{"lowGain", 2}, {"highGain", -1}, {"exciterMode", 2}, {"exciter", 15}, {"maximizer", 40}}},
    };
    p["dehummer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "50 Hz Hum"), {{"frequency", 0}, {"harmonics", 4}, {"reduction", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "60 Hz Hum"), {{"frequency", 1}, {"harmonics", 4}, {"reduction", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy 50 Hz Buzz"), {{"frequency", 0}, {"harmonics", 8}, {"reduction", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy 60 Hz Buzz"), {{"frequency", 1}, {"harmonics", 8}, {"reduction", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Auto Hum Removal"), {{"frequency", 2}, {"harmonics", 6}, {"reduction", 35}}},
    };
    p["declick"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Reduction"), {{"sensitivity", 30}, {"complexity", 80}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Reduction"), {{"sensitivity", 55}, {"complexity", 90}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Reduction"), {{"sensitivity", 85}, {"complexity", 100}}},
    };
    p["dereverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Reverb Reduction"), {{"amount", 25}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Moderate Reverb Reduction"), {{"amount", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Reverb Reduction"), {{"amount", 75}}},
    };
    p["noiseReduction"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Noise Reduction"), {{"reduction", 8}, {"sensitivity", 4}, {"smoothing", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle (Audacity default)"), {{"reduction", 12}, {"sensitivity", 6}, {"smoothing", 3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Strong"), {{"reduction", 24}, {"sensitivity", 8}, {"smoothing", 4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hiss Only"), {{"reduction", 18}, {"sensitivity", 4}, {"smoothing", 6}}},
    };
    p["dehiss"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light"), {{"reduction", 6}, {"frequency", 4000}, {"sensitivity", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tape Hiss"), {{"reduction", 15}, {"frequency", 3000}, {"sensitivity", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Camera Preamp"), {{"reduction", 20}, {"frequency", 1500}, {"sensitivity", 60}}},
    };
    p["windReduction"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Breeze"), {{"reduction", 12}, {"frequency", 150}, {"sensitivity", 40}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Strong Wind"), {{"reduction", 30}, {"frequency", 300}, {"sensitivity", 70}}},
    };
    p["deplosive"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Gentle"), {{"reduction", 10}, {"frequency", 120}, {"sensitivity", 40}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Close Mic"), {{"reduction", 24}, {"frequency", 200}, {"sensitivity", 70}}},
    };
    p["debreath"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Soften Breaths"), {{"reduction", 8}, {"sensitivity", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Remove Breaths"), {{"reduction", 30}, {"sensitivity", 60}}},
    };
    p["decrackle"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Light Crackle"), {{"sensitivity", 35}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Worn Vinyl"), {{"sensitivity", 75}}},
    };

    // ---- Pitch, Modulation, Stereo, Reverb, Delay, Creative ----------------------------
    p["pitch"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Chipmunk"), {{"semitones", 7}, {"cents", 0}, {"formant", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Voice"), {{"semitones", -5}, {"cents", 0}, {"formant", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fifth Up"), {{"semitones", 7}, {"cents", 0}, {"formant", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Up"), {{"semitones", 12}, {"cents", 0}, {"formant", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Down"), {{"semitones", -12}, {"cents", 0}, {"formant", 1}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Robot (Octave Stack)"), {{"semitones", -12}, {"cents", 0}, {"formant", 0}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Detune Thicken"), {{"semitones", 0}, {"cents", 12}, {"formant", 1}, {"mix", 50}}},
    };
    p["chorus"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Chorus"), {{"mode", 0}, {"voices", 2}, {"delay", 12}, {"rate", 0.5}, {"depth", 25}, {"feedback", 5}, {"spread", 60}, {"mix", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Classic Chorus"), {{"mode", 0}, {"voices", 2}, {"delay", 14}, {"rate", 0.8}, {"depth", 50}, {"feedback", 10}, {"spread", 80}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Wide Chorus"), {{"mode", 0}, {"voices", 4}, {"delay", 18}, {"rate", 0.7}, {"depth", 50}, {"feedback", 10}, {"spread", 100}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "80s Chorus"), {{"mode", 0}, {"voices", 2}, {"delay", 7}, {"rate", 1.2}, {"depth", 70}, {"feedback", 20}, {"spread", 100}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Jet Flanger"), {{"mode", 1}, {"rate", 0.15}, {"depth", 100}, {"feedback", 80}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metallic Flanger"), {{"mode", 1}, {"rate", 2}, {"depth", 30}, {"feedback", 90}, {"mix", 60}}},
    };
    p["tape"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Studio Reel"), {{"wow", 5}, {"flutter", 5}, {"drive", 25}, {"bump", 2}, {"highCut", 18000}, {"hiss", -90}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Old Cassette"), {{"wow", 45}, {"wowRate", 0.8}, {"flutter", 40}, {"drive", 45}, {"bump", 3}, {"highCut", 9000}, {"hiss", -55}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Worn VHS"), {{"wow", 70}, {"wowRate", 0.4}, {"flutter", 60}, {"flutterRate", 11}, {"drive", 50}, {"bump", 1}, {"highCut", 6000}, {"hiss", -48}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Warped Record"), {{"wow", 100}, {"wowRate", 0.55}, {"flutter", 10}, {"drive", 10}, {"bump", 0}, {"highCut", 12000}, {"hiss", -90}}},
    };
    p["flanger"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Jet"), {{"initial", 0.3}, {"final", 6}, {"feedback", 70}, {"rate", 0.15}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Metallic"), {{"initial", 0.5}, {"final", 2}, {"feedback", 85}, {"rate", 1.5}, {"mix", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Through Zero"), {{"initial", 0.1}, {"final", 3}, {"feedback", 40}, {"rate", 0.3}, {"inverted", 1}, {"mix", 50}}},
    };
    p["phaser"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Slow Phase"), {{"stages", 6}, {"depth", 70}, {"rate", 0.15}, {"feedback", 30}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fast Phase"), {{"stages", 8}, {"depth", 60}, {"rate", 3}, {"feedback", 40}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Deep Phase"), {{"stages", 12}, {"depth", 100}, {"rate", 0.4}, {"feedback", 70}, {"mix", 60}}},
    };
    auto ar = [](double room, double pre, double rev, double damp, double low, double high, double wet, double dry, double width) {
        return Values{{"roomSize", room}, {"preDelay", pre}, {"reverberance", rev}, {"damping", damp}, {"toneLow", low},
                      {"toneHigh", high}, {"wetGain", wet}, {"dryGain", dry}, {"width", width}, {"wetOnly", 0}};
    };
    p["audacityReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal I"), ar(70, 20, 40, 99, 100, 50, -12, 0, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal II"), ar(50, 0, 50, 99, 50, 100, -1, -1, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bathroom"), ar(16, 8, 80, 0, 0, 100, -6, 0, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room Bright"), ar(30, 10, 50, 50, 50, 100, -1, -1, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room Dark"), ar(30, 10, 50, 50, 100, 0, -1, -1, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Room"), ar(75, 10, 40, 50, 100, 70, -1, -1, 70)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Large Room"), ar(85, 10, 40, 50, 100, 80, 0, -6, 90)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Church Hall"), ar(90, 32, 60, 50, 100, 50, 0, -12, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Cathedral"), ar(90, 16, 90, 50, 100, 0, 0, -20, 100)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Big Cave"), ar(100, 55, 100, 50, 100, 0, -6, -12, 100)},
    };
    auto sr = [](double decay, double pre, double early, double diffusion, double damping, double lowCut, double highCut, double width, double mix) {
        return Values{{"decay", decay}, {"preDelay", pre}, {"early", early}, {"diffusion", diffusion}, {"damping", damping},
                      {"lowCut", lowCut}, {"highCut", highCut}, {"width", width}, {"mix", mix}, {"freeze", 0}};
    };
    p["reverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Plate"), sr(1.6, 20, 20, 85, 40, 150, 8000, 100, 20)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bathroom"), sr(0.8, 2, 60, 50, 10, 80, 12000, 80, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room"), sr(0.5, 5, 50, 60, 50, 100, 9000, 80, 20)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Medium Room"), sr(1.0, 10, 40, 70, 50, 100, 8000, 90, 22)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Large Hall"), sr(2.8, 25, 25, 80, 55, 80, 7000, 100, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Church"), sr(4.0, 35, 20, 85, 60, 80, 6000, 100, 30)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Cathedral"), sr(6.5, 40, 15, 90, 65, 60, 5000, 100, 35)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Car Interior"), sr(0.25, 1, 80, 30, 70, 150, 6000, 60, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Phone Booth"), sr(0.3, 1, 90, 20, 30, 300, 7000, 40, 30)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Hallway"), sr(1.4, 8, 60, 40, 40, 120, 8000, 70, 25)},
        {QT_TRANSLATE_NOOP("AudioPresets", "Outdoor (Slap)"), sr(0.4, 60, 10, 10, 60, 200, 6000, 100, 15)},
    };
    p["springReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Surf Guitar"), {{"decay", 3}, {"tension", 40}, {"dispersion", 85}, {"drip", 80}, {"tone", 5000}, {"mix", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Vintage Amp"), {{"decay", 1.8}, {"tension", 50}, {"dispersion", 60}, {"drip", 30}, {"tone", 3500}, {"mix", 25}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dub Splash"), {{"decay", 5}, {"tension", 70}, {"dispersion", 90}, {"drip", 60}, {"tone", 4000}, {"mix", 60}}},
    };
    p["plateReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Vocal Plate"), {{"size", 90}, {"decay", 1.8}, {"preDelay", 25}, {"damping", 40}, {"mix", 22}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bright Snare Plate"), {{"size", 80}, {"decay", 1.2}, {"preDelay", 5}, {"damping", 10}, {"mix", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Long Dark Plate"), {{"size", 140}, {"decay", 6}, {"preDelay", 40}, {"damping", 70}, {"mix", 35}}},
    };
    p["gatedReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "80s Snare"), {{"roomSize", 90}, {"decay", 4}, {"threshold", -24}, {"hold", 220}, {"release", 20}, {"mix", 60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tight Kick Room"), {{"roomSize", 50}, {"decay", 1.5}, {"threshold", -20}, {"hold", 90}, {"release", 15}, {"mix", 40}}},
    };
    p["shimmerReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Shimmer"), {{"pitch", 12}, {"shimmer", 45}, {"decay", 8}, {"mix", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fifth Pad"), {{"pitch", 7}, {"shimmer", 35}, {"decay", 10}, {"mix", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Ambient Cloud"), {{"pitch", 12}, {"shimmer", 70}, {"decay", 20}, {"damping", 60}, {"mix", 70}}},
    };
    p["surroundReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Small Room"), {{"decay", 600}, {"roomSize", 20}, {"preDelay", 8}, {"wet", 25}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Concert Hall"), {{"decay", 2600}, {"roomSize", 85}, {"preDelay", 30}, {"wet", 35}}},
    };
    p["convolutionReverb"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Bright Plate"), {{"impulse", 5}, {"dampHigh", 0}, {"mix", 30}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Big Cathedral"), {{"impulse", 4}, {"roomSize", 140}, {"mix", 45}}},
    };
    p["delay"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Slapback"), {{"time", 110}, {"feedback", 0}, {"mix", 25}, {"pingPong", 0}, {"lowCut", 150}, {"highCut", 6000}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Quarter Note at 120 BPM"), {{"time", 500}, {"feedback", 35}, {"mix", 25}, {"pingPong", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Ping-Pong Eighths at 120 BPM"), {{"time", 250}, {"feedback", 45}, {"mix", 30}, {"pingPong", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dub"), {{"time", 375}, {"feedback", 70}, {"mix", 35}, {"pingPong", 0}, {"lowCut", 300}, {"highCut", 3000}}},
    };
    p["analogDelay"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Slapback"), {{"mode", 0}, {"delay", 110}, {"feedback", 10}, {"wet", 45}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Dub Echo"), {{"mode", 1}, {"delay", 375}, {"feedback", 75}, {"trash", 30}, {"wet", 60}}},
    };
    p["multitapDelay"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Even Steps"), {{"delay1", 0.25}, {"delay2", 0.5}, {"delay3", 0.75}, {"delay4", 1}, {"mix", 40}}},
    };
    p["distortion"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Warm Overdrive"), {{"type", 2}, {"drive", 40}, {"mix", 100}, {"output", -3}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Fuzz Box"), {{"type", 4}, {"drive", 90}, {"mix", 100}, {"output", -8}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Radio Crunch"), {{"type", 1}, {"drive", 70}, {"mix", 60}, {"output", -4}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Megaphone"), {{"type", 0}, {"drive", 80}, {"threshold", -12}, {"mix", 100}, {"output", -6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Octave Fuzz (Rectifier)"), {{"type", 9}, {"drive", 60}, {"mix", 70}, {"output", -4}}},
    };
    p["voiceFilter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Clean Phone Call"), {{"type", 0}, {"amount", 20}, {"noise", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Old Radio"), {{"type", 1}, {"amount", 60}, {"noise", 30}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Stadium Megaphone"), {{"type", 2}, {"amount", 80}, {"noise", 0}, {"mix", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Police Radio"), {{"type", 3}, {"amount", 90}, {"noise", 40}, {"mix", 100}}},
    };
    p["rotary"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Chorale"), {{"speed", 0}, {"horn", 80}, {"drum", 80}, {"spread", 120}, {"drive", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Tremolo"), {{"speed", 1}, {"horn", 80}, {"drum", 70}, {"spread", 120}, {"drive", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Gritty Rock Organ"), {{"speed", 1}, {"horn", 90}, {"drum", 80}, {"spread", 150}, {"drive", 60}}},
    };
    p["ensemble"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "String Machine"), {{"rate", 0.6}, {"shimmerRate", 6}, {"depth", 70}, {"spread", 100}, {"mix", 70}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Thickener"), {{"rate", 0.3}, {"shimmerRate", 5}, {"depth", 35}, {"spread", 60}, {"mix", 35}}},
    };
    p["guitarSuite"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Clean Combo"), {{"compressor", 40}, {"distortion", 0}, {"amp", 1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Heavy Stack"), {{"compressor", 60}, {"distortion", 85}, {"distortionType", 0}, {"amp", 2}}},
    };
    p["stereo"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Mono"), {{"width", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Subtle Wide"), {{"width", 130}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Wide Stereo"), {{"width", 180}}},
    };
    p["channelMixer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Swap Channels"), {{"ll", 0}, {"lr", 100}, {"rl", 100}, {"rr", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Mono Sum"), {{"ll", 50}, {"lr", 50}, {"rl", 50}, {"rr", 50}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Left Only"), {{"ll", 100}, {"lr", 100}, {"rl", 0}, {"rr", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Right Only"), {{"ll", 0}, {"lr", 0}, {"rl", 100}, {"rr", 100}}},
    };
    p["channelVolume"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Mute Left"), {{"left", -96}, {"right", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Mute Right"), {{"left", 0}, {"right", -96}}},
    };
    p["scientificFilter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Steep Low Pass 8 kHz"), {{"type", 3}, {"mode", 0}, {"order", 8}, {"cutoff", 8000}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Butterworth High Pass 100 Hz"), {{"type", 1}, {"mode", 1}, {"order", 4}, {"cutoff", 100}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Voice Band"), {{"type", 2}, {"mode", 2}, {"order", 4}, {"cutoff", 300}, {"highCutoff", 3400}}},
    };
    p["fftFilter"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Remove Lows"), {{"point1", -60}, {"point2", -40}, {"point3", -6}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Remove Highs"), {{"point7", -20}, {"point8", -60}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Telephone"), {{"point1", -60}, {"point2", -60}, {"point3", -30}, {"point7", -40}, {"point8", -60}}},
    };
    p["loudnessRadar"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "EBU R128 (-23 LUFS)"), {{"target", -23}, {"peakMax", -1}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "ATSC A/85 (-24 LUFS)"), {{"target", -24}, {"peakMax", -2}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Streaming (-14 LUFS)"), {{"target", -14}, {"peakMax", -1}}},
    };
    p["loudnessMeter"] = p["loudnessRadar"];
    p["pannerAmbisonics"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Front Left"), {{"pan", 45}, {"elevation", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Behind"), {{"pan", 180}, {"elevation", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Overhead"), {{"pan", 0}, {"elevation", 70}}},
    };
    p["binauralizer"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Turn Left"), {{"pan", 90}, {"tilt", 0}, {"roll", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Turn Right"), {{"pan", -90}, {"tilt", 0}, {"roll", 0}}},
        {QT_TRANSLATE_NOOP("AudioPresets", "Look Up"), {{"pan", 0}, {"tilt", 45}, {"roll", 0}}},
    };

    // Filter Curve EQ: (Hz, dB) points on its log axis, at a 24 dB range.
    auto curve = [](std::initializer_list<std::pair<double, double>> points) {
        QStringList pairs;
        for (const auto &[hz, db] : points)
            pairs << QStringLiteral("%1,%2").arg(std::log(hz / 20.0) / std::log(1000.0), 0, 'f', 4).arg(0.5 + db / 48.0, 0, 'f', 4);
        return Values{{"curve", pairs.join(';')}, {"scale", 0}, {"range", 24}, {"output", 0}};
    };
    p["filterCurve"] = {
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Boost"), curve({{20, 9}, {100, 9}, {400, 0}, {20000, 0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Bass Cut"), curve({{20, -24}, {60, -18}, {150, 0}, {20000, 0}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Boost"), curve({{20, 0}, {2000, 0}, {8000, 8}, {20000, 9}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Treble Cut"), curve({{20, 0}, {2000, 0}, {8000, -12}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Telephone"), curve({{20, -24}, {200, -24}, {300, 0}, {3000, 0}, {4000, -24}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "AM Radio"), curve({{20, -24}, {80, -24}, {150, 0}, {4000, 0}, {6000, -24}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "Walkie-talkie"), curve({{20, -24}, {400, -24}, {600, 0}, {1500, 6}, {2500, 0}, {3200, -24}, {20000, -24}})},
        {QT_TRANSLATE_NOOP("AudioPresets", "RIAA Playback"),
         curve({{20, 19.3}, {50, 17.0}, {100, 13.1}, {200, 8.2}, {500, 2.6}, {1000, 0}, {2000, -2.6}, {5000, -8.2}, {10000, -13.7}, {20000, -19.6}})},
    };
    return p;
}

const QHash<QString, QVector<Preset>> &table()
{
    static const QHash<QString, QVector<Preset>> t = build();
    return t;
}

}

QVariantList forType(const QString &type)
{
    QVariantList out;
    for (const Preset &preset : table().value(type))
        out.append(QVariantMap{{"name", QCoreApplication::translate("AudioPresets", preset.name)}, {"values", preset.values}});
    return out;
}

bool has(const QString &type)
{
    return table().contains(type);
}

}

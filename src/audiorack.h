#pragma once
#include "audiodsp.h"
#include "effects.h"
#include <QHash>
#include <QMutex>
#include <QVariantMap>
#include <memory>
#include <vector>
inline thread_local bool tl_realtimeAudio = false;
class AudioNode {
public:
    virtual ~AudioNode() = default; virtual void process(const Effect &e, double time, float *samples, int frames, int rate) = 0;
    virtual void reset() = 0;
    virtual bool wide() const { return false; }
    virtual void processWide(const Effect &e, double time, float *samples, int frames, int channels, int rate) {
        Q_UNUSED(e) Q_UNUSED(time) Q_UNUSED(samples) Q_UNUSED(frames) Q_UNUSED(channels) Q_UNUSED(rate)
    }
    virtual const std::array<float, 4> *bandMeter() const { return nullptr; }
    virtual int latency() const { return 0; }
    QString key;
    const float *sidechain = nullptr;
};
class AudioRack {
public:
    bool process(int slot, const Effect &e, double time, float *samples, int frames, int rate);
    bool processWide(int slot, const Effect &e, double time, float *samples, int frames, int channels, int rate);
    static bool isWide(const QString &type);
    AudioNode *node(int slot) const { return slot >= 0 && slot < int(m_nodes.size()) ? m_nodes[size_t(slot)].get() : nullptr; }
    void reset();
    QString tag;
    std::vector<const float *> keys;
private:
    std::vector<std::unique_ptr<AudioNode>> m_nodes;
    std::vector<QString> m_types;
};
namespace audiorack {
struct ChannelMap {
    int in[2] = {0, 1};
    int out[2] = {0, 1};
    bool identity = true;
};
ChannelMap channelMap(const Effect &e);
ChannelMap parseChannelMap(const QString &text);
struct ChannelCounts {
    int in = 2;
    int out = 2;
};
ChannelCounts channelCounts(const Effect &e, int channels);
bool bypassed(const Effect &e, double time);
bool parseCurve(const QString &text, bool spline, dsp::TransferCurve &curve);
int sidechainOf(const Effect &e);
double syncedSeconds(const Effect &e, double time);
double noteSeconds(int choice, double bpm);
std::unique_ptr<AudioNode> make(const QString &type);
int latency(const Effect &e, double time, int rate);
double tailSeconds(const Effect &e, double time);
QVariantList response(const QString &type, const QVariantMap &values, const QVariantList &hz);
std::vector<double> graphicBandCenters(int count);
double transferDb(const Effect &e, double inDb);
QVariantList transfer(const QString &type, const QVariantMap &values, const QVariantList &inDb);
double distortionShape(const Effect &e, double x);
QVariantList waveshape(const QString &type, const QVariantMap &values, const QVariantList &x);
QVariantList decayCurve(const QString &type, const QVariantMap &values, double seconds, int points);
}

class LoudnessBoard {
public:
    struct Reading {
        double momentary = -120, shortTerm = -120, integrated = -120, range = 0, truePeak = -120;
        double maxMomentary = -120, maxShortTerm = -120, seconds = 0;
        bool resetAsked = false;
    };
    static LoudnessBoard &instance();
    void publish(const QString &key, const dsp::LoudnessMeter &meter);
    bool takeReset(const QString &key);
    QVariantMap reading(const QString &key) const;
    void askReset(const QString &key);
private:
    mutable QMutex m_mutex;
    QHash<QString, Reading> m_readings;
};
std::unique_ptr<AudioNode> makeEqNode(const QString &type);
std::unique_ptr<AudioNode> makeDynamicsNode(const QString &type);
std::unique_ptr<AudioNode> makeModulationNode(const QString &type);
int tapeLatency(int rate);
std::unique_ptr<AudioNode> makeSpaceNode(const QString &type);
std::unique_ptr<AudioNode> makeSpecialNode(const QString &type);
std::unique_ptr<AudioNode> makeToneNode(const QString &type);
std::unique_ptr<AudioNode> makeReverbNode(const QString &type);
std::unique_ptr<AudioNode> makePitchNode(const QString &type);
int formantShiftLatency(int rate);
std::unique_ptr<AudioNode> makeRestoreNode(const QString &type);
std::unique_ptr<AudioNode> makeMoreNode(const QString &type);
std::unique_ptr<AudioNode> makeCreativeNode(const QString &type);
int creativeLatency(const Effect &e, double time, int rate);
int restoreLatency(const Effect &e, double time, int rate);
namespace noiseprofile {
std::vector<float> measure(const float *samples, int frames, int rate);
QString encode(const std::vector<float> &profile, int rate);
std::vector<float> decode(const QString &text, int size, int rate);
inline int sizeFor(int rate) { return rate > 50000 ? 4096 : 2048; }
}
double eqResponseDb(const Effect &e, double hz, double rate);
double filterCurveDb(const Effect &e, double hz);
int filterCurveTaps(const Effect &e);
constexpr int kFilterCurveBlock = 256;

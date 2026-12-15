#pragma once
#include "audiorack.h"
#include "effects.h"
#include <array>
#include <vector>
class AudioFx {
public:
    void process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate, double timePerSample = 0);
    void processWide(const QVector<Effect> &effects, double time, float *samples, int frames, int channels, int rate); void reset();
    static int latency(const QVector<Effect> &effects, double time, int rate);
    static int tail(const QVector<Effect> &effects, double time, int rate);
    void setTag(const QString &tag) { m_rack.tag = tag; }
    void setSidechains(std::vector<const float *> keys) { m_rack.keys = std::move(keys); }
private:
    AudioRack m_rack;
    struct Modern {
        Effect source, replacement;
        bool obsolete = false, made = false;
    };
    std::vector<Modern> m_modern;
    struct Routing {
        QString text;
        audiorack::ChannelMap map; dsp::DelayLine dry;
        int latency = -1;
        bool fed = false;
        Effect latencyOf;
        int latencyRate = 0, latencyValue = 0;
        bool latencyKnown = false;
    };
    std::vector<Routing> m_routing;
    std::vector<float> m_scratch, m_input, m_pair;
    bool runSlot(int slot, const Effect &stored, const Effect &e, double time, float *samples, int frames, int rate, bool identityMap = false);
    void runChain(const QVector<Effect> &effects, int from, int to, double time, float *samples, int frames, int rate, double timePerSample, bool identityMap);
public:
    std::array<float, 4> bandReduction{};
};

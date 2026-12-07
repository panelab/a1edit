#include "audiofx.h"

#include <cmath>

int AudioFx::latency(const QVector<Effect> &effects, double time, int rate)
{
    int total = 0;
    for (const Effect &stored : effects) {
        Effect replacement;
        const Effect &e = effects::modernize(stored, &replacement) ? replacement : stored;
        total += audiorack::latency(e, time, rate);
    }
    return total;
}

int AudioFx::tail(const QVector<Effect> &effects, double time, int rate)
{
    double seconds = 0;
    for (const Effect &stored : effects) {
        Effect replacement;
        const Effect &e = effects::modernize(stored, &replacement) ? replacement : stored;
        seconds += audiorack::tailSeconds(e, time);
    }
    return int(std::min(seconds, 15.0) * rate);
}

void AudioFx::reset()
{
    m_rack.reset();
    bandReduction = {};
}

void AudioFx::processWide(const QVector<Effect> &effects, double time, float *samples, int frames, int channels, int rate)
{
    if (channels == 2) {
        process(effects, time, samples, frames, rate);
        return;
    }
    const auto isWide = [&](int slot) { return effects[slot].enabled && AudioRack::isWide(effects[slot].type); };
    // A pair effect with its own Channel Map picks its two channels from
    // the whole bus (the center, the surrounds) and puts them back where
    // the map says, so it runs alone.
    const auto mapped = [&](int slot) {
        return effects[slot].enabled && !isWide(slot) && !audiorack::channelMap(effects[slot]).identity;
    };
    if (m_pair.size() < size_t(frames) * 2)
        m_pair.resize(size_t(frames) * 2);
    float *pair = m_pair.data();
    for (int slot = 0; slot < effects.size();) {
        if (isWide(slot)) {
            if (!audiorack::bypassed(effects[slot], time))
                m_rack.processWide(slot, effects[slot], time, samples, frames, channels, rate);
            ++slot;
            continue;
        }
        if (mapped(slot)) {
            const audiorack::ChannelMap map = audiorack::channelMap(effects[slot]);
            for (int i = 0; i < frames; ++i)
                for (int c = 0; c < 2; ++c)
                    pair[size_t(i) * 2 + c] = map.in[c] >= 0 && map.in[c] < channels ? samples[size_t(i) * channels + map.in[c]] : 0.0f;
            runChain(effects, slot, slot + 1, time, pair, frames, rate, 0, true);
            // Bypassed, the bus keeps its dry sound; otherwise a channel
            // no effect channel goes to keeps it too.
            if (!audiorack::bypassed(effects[slot], time))
                for (int o = 0; o < channels; ++o) {
                    if (map.out[0] != o && map.out[1] != o)
                        continue;
                    for (int i = 0; i < frames; ++i) {
                        float sum = 0;
                        for (int c = 0; c < 2; ++c)
                            if (map.out[c] == o)
                                sum += pair[size_t(i) * 2 + c];
                        samples[size_t(i) * channels + o] = sum;
                    }
                }
            ++slot;
            continue;
        }
        // A run of pair effects: the chain with everything else switched
        // off, so each keeps its slot (and its state).
        int end = slot;
        while (end < effects.size() && !isWide(end) && !mapped(end))
            ++end;
        bool any = false;
        for (int k = slot; k < end && !any; ++k)
            any = effects[k].enabled;
        if (any) {
            for (int i = 0; i < frames; ++i) {
                pair[size_t(i) * 2] = samples[size_t(i) * channels];
                pair[size_t(i) * 2 + 1] = samples[size_t(i) * channels + 1];
            }
            runChain(effects, slot, end, time, pair, frames, rate, 0, false);
            for (int i = 0; i < frames; ++i) {
                samples[size_t(i) * channels] = pair[size_t(i) * 2];
                samples[size_t(i) * channels + 1] = pair[size_t(i) * 2 + 1];
            }
        }
        slot = end;
    }
}

// One slot over a slice: Bypass (the dry sound, delayed by the effect's
// latency, while the node keeps running on a copy so it stays in step),
// else the Channel Map around the node. An output channel no effect
// channel goes to keeps its dry sound.
bool AudioFx::runSlot(int slot, const Effect &stored, const Effect &e, double time, float *samples, int frames, int rate,
                      bool identityMap)
{
    Routing &route = m_routing[size_t(slot)];
    static const audiorack::ChannelMap identity;
    const int latency = std::max(0, route.latency);
    const size_t count = size_t(frames) * 2;
    const bool bypassed = audiorack::bypassed(stored, time);
    // The common case, nothing to route: the node alone. The dry line is
    // kept fed only where keyed Bypass may switch over to it.
    const auto bypassKey = stored.params.constFind(QStringLiteral("bypass"));
    const bool keyedBypass = bypassKey != stored.params.cend() && bypassKey->animated();
    const audiorack::ChannelMap &map = identityMap ? identity : route.map;
    if (!bypassed && map.identity && (latency == 0 || !keyedBypass)) {
        route.fed = false;
        return m_rack.process(slot, e, time, samples, frames, rate);
    }
    if (m_input.size() < count)
        m_input.resize(count);
    std::copy(samples, samples + count, m_input.begin());
    // The dry sound lined up with what the node gives back.
    auto dryAligned = [&]() {
        if (latency == 0)
            return;
        // Fed again after a while: what it held is long gone, not this sound's past.
        if (!route.fed)
            route.dry.clear();
        route.fed = true;
        for (int i = 0; i < frames; ++i) {
            route.dry.write(m_input[size_t(i) * 2], m_input[size_t(i) * 2 + 1]);
            m_input[size_t(i) * 2] = route.dry.read(0, latency);
            m_input[size_t(i) * 2 + 1] = route.dry.read(1, latency);
            route.dry.advance();
        }
    };
    if (bypassed) {
        if (latency > 0) {
            if (m_scratch.size() < count)
                m_scratch.resize(count);
            std::copy(samples, samples + count, m_scratch.begin());
            m_rack.process(slot, e, time, m_scratch.data(), frames, rate);
            dryAligned();
            std::copy(m_input.begin(), m_input.begin() + std::ptrdiff_t(count), samples);
        }
        return false;
    }
    if (!map.identity)
        for (int i = 0; i < frames; ++i) {
            const float x[2] = {m_input[size_t(i) * 2], m_input[size_t(i) * 2 + 1]};
            for (int c = 0; c < 2; ++c)
                samples[i * 2 + c] = map.in[c] >= 0 && map.in[c] < 2 ? x[map.in[c]] : 0.0f;
        }
    const bool ran = m_rack.process(slot, e, time, samples, frames, rate);
    dryAligned();
    if (!map.identity)
        for (int i = 0; i < frames; ++i) {
            const float y[2] = {samples[i * 2], samples[i * 2 + 1]};
            for (int o = 0; o < 2; ++o) {
                float sum = 0;
                bool fed = false;
                for (int c = 0; c < 2; ++c)
                    if (map.out[c] == o) {
                        sum += y[c];
                        fed = true;
                    }
                samples[i * 2 + o] = fed ? sum : m_input[size_t(i) * 2 + o];
            }
        }
    return ran;
}

void AudioFx::process(const QVector<Effect> &effects, double time, float *samples, int frames, int rate, double timePerSample)
{
    runChain(effects, 0, int(effects.size()), time, samples, frames, rate, timePerSample, false);
}

void AudioFx::runChain(const QVector<Effect> &effects, int from, int to, double time, float *samples, int frames, int rate,
                       double timePerSample, bool identityMap)
{
    if (m_modern.size() < size_t(effects.size()))
        m_modern.resize(size_t(effects.size()));
    for (int slot = std::max(0, from); slot < std::min(to, int(effects.size())); ++slot) {
        // An obsolete effect plays as its replacement.
        Modern &modern = m_modern[size_t(slot)];
        if (!modern.made || !(modern.source == effects[slot])) {
            modern.source = effects[slot];
            modern.replacement = Effect();
            modern.obsolete = effects::modernize(effects[slot], &modern.replacement);
            modern.made = true;
        }
        const Effect &e = modern.obsolete ? modern.replacement : effects[slot];
        if (!e.enabled)
            continue;
        bool keyed = false;
        if (timePerSample > 0 && frames > 64)
            for (auto it = e.params.cbegin(); it != e.params.cend() && !keyed; ++it)
                keyed = it->animated();
        const Effect &stored = effects[slot];
        if (!keyed && timePerSample > 0 && frames > 64)
            if (const auto it = stored.params.constFind(QStringLiteral("bypass")); it != stored.params.cend())
                keyed = it->animated();
        if (m_routing.size() < size_t(effects.size()))
            m_routing.resize(size_t(effects.size()));
        Routing &route = m_routing[size_t(slot)];
        static const QString channelMapKey = QStringLiteral("channelMap");
        const auto mapIt = stored.strings.constFind(channelMapKey);
        const QString mapText = mapIt != stored.strings.cend() ? mapIt->toString() : QString();
        if (mapText != route.text) {
            route.text = mapText;
            route.map = audiorack::channelMap(stored);
        }
        // Worked out again only when the effect (a shared copy compares in
        // O(1)) or the rate changes; keyframed effects every block.
        bool animated = false;
        for (auto it = e.params.cbegin(); it != e.params.cend() && !animated; ++it)
            animated = it->animated();
        if (animated || !route.latencyKnown || route.latencyRate != rate || !(route.latencyOf == e)) {
            route.latencyValue = audiorack::latency(e, time, rate);
            route.latencyOf = e;
            route.latencyRate = rate;
            route.latencyKnown = true;
        }
        const int latency = route.latencyValue;
        if (latency != route.latency) {
            route.latency = latency;
            route.dry.resize(size_t(std::max(0, latency)) + 1);
            route.dry.clear();
        }
        bool ran = false;
        if (keyed) {
            for (int at = 0; at < frames; at += 64)
                ran |= runSlot(slot, stored, e, time + at * timePerSample, samples + size_t(at) * 2, std::min(64, frames - at), rate, identityMap);
        } else {
            ran = runSlot(slot, stored, e, time, samples, frames, rate, identityMap);
        }
        if (ran)
            if (const AudioNode *node = m_rack.node(slot))
                if (const std::array<float, 4> *meter = node->bandMeter())
                    bandReduction = *meter;
    }
}

// A loadable VST3 processor with an unmistakable signal: swap channels
// and halve both. It rejects processing outside its active lifecycle.
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include <cstring>

using namespace Steinberg;
using namespace Steinberg::Vst;
namespace {
const TUID cid = INLINE_UID(0x01234567, 0x89ABCDEF, 0x01234567, 0x89ABCDEF);

class Swap final : public IComponent, public IAudioProcessor {
    uint32 refs = 1;
    bool active = false, running = false;
public:
    uint32 PLUGIN_API addRef() override { return ++refs; }
    uint32 PLUGIN_API release() override
    {
        if (--refs)
            return refs;
        delete this;
        return 0;
    }
    tresult PLUGIN_API queryInterface(const TUID id, void **out) override
    {
        if (memcmp(id, IAudioProcessor_iid, 16))
            return kNoInterface;
        *out = static_cast<IAudioProcessor *>(this);
        addRef();
        return kResultOk;
    }
    tresult PLUGIN_API initialize(FUnknown *host) override { return host ? kResultOk : kResultFalse; }
    tresult PLUGIN_API terminate() override { return kResultOk; }
    tresult PLUGIN_API getControllerClassId(TUID) override { return kResultFalse; }
    tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
    int32 PLUGIN_API getBusCount(MediaType type, BusDirection) override { return type == kAudio; }
    tresult PLUGIN_API getBusInfo(MediaType, BusDirection, int32, BusInfo &) override { return kNotImplemented; }
    tresult PLUGIN_API getRoutingInfo(RoutingInfo &, RoutingInfo &) override { return kNotImplemented; }
    tresult PLUGIN_API activateBus(MediaType, BusDirection, int32, TBool) override { return kResultOk; }
    tresult PLUGIN_API setActive(TBool value) override { active = value; return kResultOk; }
    tresult PLUGIN_API setState(IBStream *) override { return kNotImplemented; }
    tresult PLUGIN_API getState(IBStream *) override { return kNotImplemented; }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement *in, int32, SpeakerArrangement *out, int32) override
    {
        return *in == SpeakerArr::kStereo && *in == *out ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API getBusArrangement(BusDirection, int32, SpeakerArrangement &layout) override
    {
        layout = SpeakerArr::kStereo;
        return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 n) override { return n == kSample32 ? kResultOk : kResultFalse; }
    uint32 PLUGIN_API getLatencySamples() override { return 17; }
    tresult PLUGIN_API setupProcessing(ProcessSetup &setup) override { return setup.sampleRate > 0 ? kResultOk : kResultFalse; }
    tresult PLUGIN_API setProcessing(TBool value) override { running = value; return kResultOk; }
    tresult PLUGIN_API process(ProcessData &data) override
    {
        if (!running || !active || data.numSamples > 1024)
            return kResultFalse;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < data.numSamples; ++i)
                data.outputs->channelBuffers32[c][i] = 0.5f * data.inputs->channelBuffers32[1 - c][i];
        return kResultOk;
    }
    uint32 PLUGIN_API getTailSamples() override { return 0; }
};

class Factory final : public IPluginFactory {
public:
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID, void **) override { return kNoInterface; }
    tresult PLUGIN_API getFactoryInfo(PFactoryInfo *) override { return kNotImplemented; }
    int32 PLUGIN_API countClasses() override { return 1; }
    tresult PLUGIN_API getClassInfo(int32, PClassInfo *info) override
    {
        *info = PClassInfo(cid, 1, kVstAudioEffectClass, "Swap");
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(FIDString id, FIDString iid, void **out) override
    {
        if (memcmp(id, cid, 16) || memcmp(iid, IComponent_iid, 16))
            return kNoInterface;
        *out = static_cast<IComponent *>(new Swap);
        return kResultOk;
    }
};
}

extern "C" SMTG_EXPORT_SYMBOL IPluginFactory *PLUGIN_API GetPluginFactory()
{
    static Factory factory;
    return &factory;
}

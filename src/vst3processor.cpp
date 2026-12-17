#include "vst3processor.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsthostapplication.h"

#include <QFile>
#include <QLibrary>
#include <algorithm>
#include <atomic>
#include <cstring>
#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#elif defined(Q_OS_LINUX)
#include <dlfcn.h>
#endif

namespace vst3 {
using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {
constexpr int block = 1024;
class Host final : public IHostApplication {
    std::atomic<uint32> refs{1};
public:
    uint32 PLUGIN_API addRef() override { return ++refs; }
    uint32 PLUGIN_API release() override { return --refs; }
    tresult PLUGIN_API queryInterface(const TUID id, void **out) override
    {
        *out = nullptr;
        if (memcmp(id, IHostApplication_iid, 16) && memcmp(id, FUnknown_iid, 16))
            return kNoInterface;
        *out = this;
        addRef();
        return kResultOk;
    }
    tresult PLUGIN_API getName(String128 name) override
    {
        std::copy_n(u"A1Edit", 7, name);
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(TUID, TUID, void **out) override
    {
        *out = nullptr;
        return kNoInterface;
    }
};

QByteArray classId(const TUID id)
{
    QByteArray bytes(id, 16);
#if COM_COMPATIBLE
    std::reverse(bytes.begin(), bytes.begin() + 4);
    std::reverse(bytes.begin() + 4, bytes.begin() + 6);
    std::reverse(bytes.begin() + 6, bytes.begin() + 8);
#endif
    return bytes.toHex();
}
}

struct Processor::Impl {
    Host host;
    QLibrary module;
    bool (*leave)() = nullptr;
#ifdef Q_OS_MACOS
    CFBundleRef bundle = nullptr;
#endif
    IPluginFactory *factory = nullptr;
    IComponent *component = nullptr;
    IAudioProcessor *processor = nullptr;
    bool initialized = false, active = false, running = false;
    int channels = 0, rate = 0;
    float planes[4][block]{};

    explicit Impl(const Plugin &p) : module(p.binary)
    {
        if (p.binary.isEmpty() || !module.load())
            return;
#ifdef Q_OS_MACOS
        if (auto enter = reinterpret_cast<bool (*)(CFBundleRef)>(module.resolve("bundleEntry"))) {
            const QByteArray path = QFile::encodeName(p.bundle);
            auto url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.data()), path.size(), true);
            if (!url)
                return;
            bundle = CFBundleCreate(nullptr, url);
            CFRelease(url);
            if (!bundle || !enter(bundle))
                return;
            leave = reinterpret_cast<bool (*)()>(module.resolve("bundleExit"));
        }
#elif defined(Q_OS_WIN)
        if (auto enter = reinterpret_cast<bool (*)()>(module.resolve("InitDll"))) {
            if (!enter())
                return;
            leave = reinterpret_cast<bool (*)()>(module.resolve("ExitDll"));
        }
#elif defined(Q_OS_LINUX)
        if (auto enter = reinterpret_cast<bool (*)(void *)>(module.resolve("ModuleEntry"))) {
            void *handle = dlopen(QFile::encodeName(p.binary).constData(), RTLD_NOW | RTLD_NOLOAD);
            if (!handle)
                return;
            const bool ok = enter(handle);
            dlclose(handle);
            if (!ok)
                return;
            leave = reinterpret_cast<bool (*)()>(module.resolve("ModuleExit"));
        }
#endif
        auto get = reinterpret_cast<GetFactoryProc>(module.resolve("GetPluginFactory"));
        if (!get || !(factory = get()))
            return;
        const int count = factory->countClasses();
        for (int i = 0; i < count; ++i) {
            PClassInfo info{};
            if (factory->getClassInfo(i, &info) != kResultOk || strcmp(info.category, kVstAudioEffectClass))
                continue;
            if (!p.useFirstClass && classId(info.cid) != p.cid.toLatin1().toLower())
                continue;
            if (factory->createInstance(info.cid, IComponent_iid, reinterpret_cast<void **>(&component)) != kResultOk || !component)
                return;
            initialized = component->initialize(&host) == kResultOk;
            if (!initialized || component->queryInterface(IAudioProcessor_iid, reinterpret_cast<void **>(&processor)) != kResultOk
                || !processor || processor->canProcessSampleSize(kSample32) != kResultOk)
                return;
            if (component->getBusCount(kAudio, kInput) != 1 || component->getBusCount(kAudio, kOutput) != 1)
                return;
            for (auto layout : {SpeakerArr::kStereo, SpeakerArr::kMono}) {
                SpeakerArrangement in = layout, out = layout;
                if (processor->setBusArrangements(&in, 1, &out, 1) == kResultOk
                    && component->activateBus(kAudio, kInput, 0, true) == kResultOk
                    && component->activateBus(kAudio, kOutput, 0, true) == kResultOk) {
                    channels = layout == SpeakerArr::kStereo ? 2 : 1;
                    return;
                }
            }
            return;
        }
    }

    void stop()
    {
        if (running)
            processor->setProcessing(false);
        if (active)
            component->setActive(false);
        running = active = false;
    }
    ~Impl()
    {
        stop();
        if (processor)
            processor->release();
        if (initialized)
            component->terminate();
        if (component)
            component->release();
        if (factory)
            factory->release();
        if (leave)
            leave();
#ifdef Q_OS_MACOS
        if (bundle)
            CFRelease(bundle);
#endif
    }
};

Processor::Processor(const Plugin &p) : d(std::make_unique<Impl>(p)) {}
Processor::~Processor() = default;
void Processor::reset() { d->stop(); }
int Processor::latency() const { return d->running ? int(d->processor->getLatencySamples()) : 0; }

bool Processor::render(const float *input, float *output, int frames, int rate)
{
    if (!d->channels)
        return false;
    if (!d->running || rate != d->rate) {
        d->stop();
        ProcessSetup setup{kRealtime, kSample32, block, double(rate)};
        if (d->processor->setupProcessing(setup) != kResultOk || d->component->setActive(true) != kResultOk)
            return false;
        d->active = true;
        if (d->processor->setProcessing(true) != kResultOk)
            return false;
        d->running = true;
        d->rate = rate;
    }
    float *src[] = {d->planes[0], d->planes[1]}, *dst[] = {d->planes[2], d->planes[3]};
    AudioBusBuffers in{}, out{};
    in.channelBuffers32 = src;
    out.channelBuffers32 = dst;
    in.numChannels = out.numChannels = d->channels;
    ProcessData data;
    data.numInputs = data.numOutputs = 1;
    data.inputs = &in;
    data.outputs = &out;
    for (int offset = 0; offset < frames; offset += block) {
        const int n = std::min(block, frames - offset);
        for (int i = 0; i < n; ++i) {
            const float *pair = input + 2 * (offset + i);
            src[0][i] = d->channels == 1 ? (pair[0] + pair[1]) * 0.5f : pair[0];
            src[1][i] = pair[1];
            dst[0][i] = dst[1][i] = 0;
        }
        in.silenceFlags = out.silenceFlags = 0;
        data.numSamples = n;
        if (d->processor->process(data) != kResultOk)
            return false;
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c) {
                const int channel = c % d->channels;
                output[2 * (offset + i) + c] = out.silenceFlags & (1ULL << channel) ? 0.f : dst[channel][i];
            }
    }
    return true;
}
}

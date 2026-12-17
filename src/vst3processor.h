#pragma once

#include "vst3host.h"
#include <memory>

namespace vst3 {
class Processor {
public:
    explicit Processor(const Plugin &plugin);
    ~Processor();
    bool render(const float *input, float *output, int frames, int rate);
    void reset();
    int latency() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
}

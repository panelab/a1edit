#pragma once
namespace machinebench {
constexpr int kVersion = 1;
struct Result {
    double h264Fps = 0;
    double hevcFps = 0;
    bool valid() const { return h264Fps > 0 && hevcFps > 0; }
};
Result run();
bool slow(const Result &result);
void setStored(const Result &result);
Result stored();
}

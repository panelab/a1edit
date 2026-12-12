#pragma once

// A timed check of this machine, once, a while after its first start (#115):
// two seconds each of a bundled 1080p H.264 and HEVC clip decoded in
// software on as many threads as playback would use. Thread count, RAM and
// GPU memory say what a machine has; this says what it does with them. A
// processor that can't decode 1080p30 with room to spare rates "low"
// whatever its thread count (Settings::machineClass), and the low-end
// settings are offered (#116).
namespace machinebench {

// Bumped when the clips or the measure change: an older result is run again.
constexpr int kVersion = 1;

struct Result {
    double h264Fps = 0;
    double hevcFps = 0;
    bool valid() const { return h264Fps > 0 && hevcFps > 0; }
};

// Decodes both clips; seconds of work on a slow machine, so never on the
// GUI thread. Invalid when a clip didn't decode (a build without HEVC).
Result run();

// Below 2x real time for H.264 or 1.5x for HEVC at 1080p30: playback
// would drop frames as soon as a second layer or an effect comes along.
bool slow(const Result &result);

// What the last run found, kept in the settings and handed over at start
// (Settings), read by machineClass() and the compatibility check.
void setStored(const Result &result);
Result stored();

} // namespace machinebench

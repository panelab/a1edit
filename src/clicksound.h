#pragma once
#include <QString>
#include <QVector>
#include <memory>
#include <vector>
struct Clip;
struct TimelineState;
namespace clicksound {
enum Sound { SoftTick = 0, Mechanical = 1, TrackpadTap = 2, SoundCount = 3 };
constexpr double defaultVolumeDb = -10;
QString encodeTimes(const QVector<double> &seconds);
std::shared_ptr<const std::vector<quint32>> decodeTimes(const QString &packed);
const std::vector<float> &waveform(int sound, int rate);
void render(const std::vector<quint32> &ticks, int sound, int rate, double sourceSample, int frames, float *out);
void renderClip(const Clip &clip, int rate, double sourceSample, int frames, float *out);
const Clip *clipFor(const TimelineState &state, int videoId);
int place(TimelineState &state, int videoId, bool on, int sound, double volumeDb);
int sync(TimelineState &state, int videoId);
bool isSoundKey(const QString &key);
}

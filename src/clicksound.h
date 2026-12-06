#pragma once

#include <QString>
#include <QVector>

#include <memory>
#include <vector>

struct Clip;
struct TimelineState;

// Click sounds for screen recordings: one "clicks" audio clip under a
// recording, linked to it, that plays a short click at every button press
// in the recording's cursor sidecar. The clip is real audio on a real track
// (visible, mixable, movable, undoable with the edit that made it) but holds
// no file: the press times live in the clip (Clip::item "clicks") and the
// mixer synthesizes the clicks as it reads the clip, so it costs nothing
// to make, nothing on disk, and nothing to play when there is none.
namespace clicksound {

enum Sound { SoftTick = 0, Mechanical = 1, TrackpadTap = 2, SoundCount = 3 };
constexpr double defaultVolumeDb = -10;

// The press times packed for Clip::item: base64 of little-endian 32-bit
// counts of 10 microseconds (sample-accurate at 96 kHz, up to 11 hours).
QString encodeTimes(const QVector<double> &seconds);
// Unpacked into 10-microsecond ticks, sorted. Cached by the packed text,
// so the mixer pays for decoding once, not every audio block.
std::shared_ptr<const std::vector<quint32>> decodeTimes(const QString &packed);

// The sound itself at `rate` Hz, mono, peaking near -3 dBFS. Made once
// per sound and rate and kept.
const std::vector<float> &waveform(int sound, int rate);

// Adds the clicks that sound in [sourceSample, sourceSample + frames) to
// `out` (stereo, interleaved): the clip's source samples at `rate`, the
// same scale the mixer reads media at. Only the presses in the window are
// visited (a binary search finds the first).
void render(const std::vector<quint32> &ticks, int sound, int rate, double sourceSample, int frames, float *out);
// Readers for a "clicks" clip.
void renderClip(const Clip &clip, int rate, double sourceSample, int frames, float *out);

// The "clicks" clip linked to video clip `videoId`, or nullptr.
const Clip *clipFor(const TimelineState &state, int videoId);

// Makes the clip under recording `videoId` match `on`, `sound` and
// `volumeDb`: places it on a free audio track (adding one if every track is
// busy there), updates the one already there instead of adding another, or
// removes it when `on` is false. Needs the recording's sidecar to have
// presses. Returns how many presses sound (0 when off or none).
int place(TimelineState &state, int videoId, bool on, int sound, double volumeDb);
// The same from the clip's Cursor and Clicks settings (Click Sound, Sound,
// Click Volume); called whenever one of them changes.
int sync(TimelineState &state, int videoId);
// Whether `key` on Cursor and Clicks is one of the click sound settings.
bool isSoundKey(const QString &key);

}

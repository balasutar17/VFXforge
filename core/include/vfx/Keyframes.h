// VFX Forge core: keyframes on the effect's timeline.
//
// A layer can animate a few of its settings over time, in seconds from the
// layer's start (so moving or delaying a layer takes its animation along),
// the way an animation program does: where the emitter is, which
// way it turns, how much it emits, how fast and how big its particles start,
// and how see-through and glowing the whole layer is. Each animated setting
// is a track of keyframes; between two keys the value runs straight, eases
// along a curve (a Bezier, shaped by each key's speed and influence, as in
// After Effects), or holds until the next key.
//
// What happens at a moment depends only on the keys, so a track is read the
// same way by the simulation, the exports and the graph editor.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace vfx {

// How the value leaves a key (out) or arrives at it (in).
enum class KeyInterp : unsigned char { Linear, Bezier, Hold };

struct Keyframe {
    double time = 0;   // seconds from the layer's start
    double value = 0;
    KeyInterp in = KeyInterp::Linear;
    KeyInterp out = KeyInterp::Linear;  // Hold keeps the value until the next key
    // Bezier handles: the speed (value per second) at the key, and how far
    // its pull reaches into the stretch beside it (a share of it, 0.01 to 1).
    // A third is After Effects' Easy Ease.
    double inSpeed = 0, inInfluence = 1.0 / 3.0;
    double outSpeed = 0, outInfluence = 1.0 / 3.0;
    bool operator==(const Keyframe&) const = default;
};

struct Track {
    std::string channel;          // one of keyframeChannels()
    std::vector<Keyframe> keys;   // sorted by time, no two at the same time
    bool operator==(const Track&) const = default;
};

// What a layer can animate.
struct KeyChannel {
    const char* key;      // "x", "emission"
    const char* label;    // "Position X", "Emission"
    const char* help;
    double resting;       // the value when not animated
    double minimum;       // values below are read as this
    double maximum;       // and above as this
    bool percent;         // shown as a percentage of 1 (1 is 100%)
    bool threeDOnly;
};

// The channels, in the order the timeline lists them.
const std::vector<KeyChannel>& keyframeChannels();
const KeyChannel* findChannel(std::string_view key);
int channelIndex(std::string_view key);  // -1 when unknown

inline constexpr int kChannelX = 0, kChannelY = 1, kChannelZ = 2, kChannelTurn = 3, kChannelEmission = 4,
                     kChannelSpeed = 5, kChannelSize = 6, kChannelOpacity = 7, kChannelGlow = 8;
inline constexpr int kChannelCount = 9;
inline constexpr std::size_t kMaxKeysPerTrack = 512;

// The value of a track at a moment: the first key's value before it, the
// last key's after it. An empty track has no value of its own; `resting`
// is returned.
double evalTrack(const std::vector<Keyframe>& keys, double time, double resting = 0.0);

// The highest and lowest the track goes, curves included.
void trackRange(const std::vector<Keyframe>& keys, double& low, double& high);

// Puts keys in time order and settles anything a file or a drag could get
// wrong: two keys at one moment (the later in the list wins), influences
// out of range, numbers that are not numbers.
std::vector<Keyframe> tidyKeys(std::vector<Keyframe> keys);

// The ready-made ways of keying, as an animation program offers them.
enum class KeyEase { Linear, Ease, EaseIn, EaseOut, Hold, Smooth };
// Applies one to key i (both its sides, as the kind says). Ease In shapes
// the arrival, Ease Out the departure; Smooth bends through the key at the
// slope its neighbours suggest.
void applyEase(std::vector<Keyframe>& keys, std::size_t i, KeyEase ease);
KeyEase easeFromName(std::string_view name);  // "linear", "ease", "easeIn", "easeOut", "hold", "smooth"
const char* easeName(KeyEase ease);

// The two handles of the curve leaving key i (toward key i+1), as points
// (time, value), for drawing and dragging; false when that stretch is not
// a curve or there is no next key.
bool curveHandles(const std::vector<Keyframe>& keys, std::size_t i, double& t1, double& v1, double& t2, double& v2);

}  // namespace vfx

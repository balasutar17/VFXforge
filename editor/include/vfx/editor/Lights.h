// VFX Forge editor: effect lights, the light an effect casts on what is
// around it.
//
// A layer with an Effect Light module carries a point light at its emitter:
// a flash when the layer starts or at each of its bursts (an explosion
// lighting the ground orange for a moment), or steady light while the layer
// lasts (a fire flickering on the walls). It follows the emitter, keyframed
// movement included. Everything here is plain arithmetic on the time, so the
// preview and the Unity script (VFXForgeLight.cs, the same formulas) agree.
#pragma once

#include <vector>

#include "vfx/Effect.h"
#include "vfx/Keyframes.h"
#include "vfx/Value.h"

namespace vfx::editor {

// One light as the effect plays it.
struct LightSource {
    Id layer;
    bool steady = false;
    std::vector<double> flashes;  // for a flash: when each comes, seconds of the pass
    double on = 0, off = 0;       // for steady light: from when to when, seconds of the pass
    Color color{1, 0.45, 0.12, 1};
    float intensity = 2;
    float radius = 4;             // units
    float fade = 0.4f;            // seconds
    float flicker = 0.15f;
    float height = 0.5f;          // units toward the camera
    float phase[3] = {0, 0, 0};   // where the flicker's three waves start
    // Where the emitter is: its own position, its keyed movement (seconds
    // from the layer's start), and when the layer starts.
    float offset[3] = {0, 0, 0};
    std::vector<Keyframe> track[3];
    double layerStart = 0;
};

// Every light of the effect. Disabled layers are left out.
std::vector<LightSource> lightSources(const Effect& effect);
bool hasLights(const Effect& effect);

// A light at one moment: where it is (units), how bright and what colour
// (linear colour times strength), and how far it reaches.
struct LightNow {
    Id layer;
    float x = 0, y = 0, z = 0;
    float r = 0, g = 0, b = 0;
    float strength = 0;
    float radius = 1;
};

// How strong a light is `local` seconds after it flashed (0 to 1): up in a
// few hundredths of a second, then dying away as the square of what is left.
float flashEnvelope(double local, float fade);
// How steady light flickers: 1 plus or minus up to half the flicker.
float flickerAt(double t, float flicker, const float phase[3]);

// The lights at `time` seconds of the effect's clock, the faint ones (under
// a hundredth of full) left out. A looping effect repeats them every pass,
// a flash at the end of one pass still fading at the start of the next.
std::vector<LightNow> lightsAt(const Effect& effect, const std::vector<LightSource>& sources, double time);

// How much a light reaches a point `distance` units from it: 1 at the
// light, smoothly down to 0 at its radius.
float lightFalloff(float distance, float radius);

}  // namespace vfx::editor

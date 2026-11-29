// VFX Forge editor: camera impacts, a shake and an impact flash.
//
// A layer with a Camera Impact module throws the camera when it starts, or
// at each of its bursts (the same moments a sound on it would play). The
// shake is strongest at once and dies away; the flash lasts a few frames,
// strongest on the first. Everything here is plain arithmetic on the time,
// so the preview, the exported frames and the Unity script (which follows
// the same formulas) agree.
#pragma once

#include <cstdint>
#include <vector>

#include "vfx/Effect.h"
#include "vfx/Value.h"

namespace vfx::editor {

struct ImpactEvent {
    Id layer;
    double time = 0;          // seconds from the pass's start
    float shake = 0;          // units, at most
    float shakeTime = 0.35f;  // seconds to settle
    float shakeSpeed = 22;    // shakes per second
    float shakeTurn = 1;      // degrees of roll, at most
    float flash = 0;          // 0 to 1
    Color flashColor{1, 1, 1, 1};
    int flashFrames = 2;
    bool flashBehind = true;
    // Where in their swing the three shakes (across, up, roll) start: each
    // is three waves (see shakeWave), so nine starting points in all.
    float phase[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
};

// Every impact of one pass of the effect, in time order. Disabled layers
// and layers without an impact are left out.
std::vector<ImpactEvent> impactEvents(const Effect& effect);

// One of the shake's three motions at `t` seconds into it, -1 to 1: three
// waves at 1, 1.73 and 2.91 times the speed, weighted 0.6, 0.3 and 0.1, so
// that it never quite repeats.
float shakeWave(float t, float speed, const float phase[3]);

// The camera at one moment: how far it is thrown (units), how far it rolls
// (degrees), and the flash on screen.
struct CameraKick {
    float x = 0, y = 0;
    float roll = 0;
    Color flash{1, 1, 1, 0};  // a is how strong; 0 for none
    bool flashBehind = true;
    bool any() const { return x != 0.0f || y != 0.0f || roll != 0.0f || flash.a > 0.0f; }
};

// The camera at `time` seconds of the effect's clock. A looping effect
// repeats its impacts every pass. The flash counts whole frames at the
// effect's frame rate.
CameraKick cameraKickAt(const Effect& effect, const std::vector<ImpactEvent>& events, double time);

bool hasImpact(const Effect& effect);

struct Picture;
struct View;

// How many pixels a unit is at the middle of a view: where a shake measured
// in units is turned into pixels.
float pixelsPerUnitAtMiddle(const View& view, bool flat);

// Puts a camera kick into a finished picture: the picture is moved and
// turned as the camera was (what is uncovered at the edges is background:
// see-through, or `background` when not), then the flash goes behind what is
// drawn or over all of it.
void applyCameraKick(Picture& picture, const CameraKick& kick, float pixelsPerUnit, bool transparent,
                     const Color& background = Color{0, 0, 0, 1});

// Lays a picture with see-through parts over a solid screen colour (0 to 1).
// A flash behind the effect needs the effect drawn over nothing first, then
// the flash, then the background.
void flattenOnto(Picture& picture, const Color& background);

}  // namespace vfx::editor

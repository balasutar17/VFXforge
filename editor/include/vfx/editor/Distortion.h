// VFX Forge editor: distortion, a layer that bends what is behind it.
//
// Distortion layers draw no colour. They are drawn on their own into a mask
// (see SpritePass::DistortionMask): red where there is heat haze, green
// where there is a lens. The finished picture is then bent by it:
//
//   haze: every pixel is pushed a little this way and that by ripples that
//         drift upward with time, as hot air does, as far as red says;
//   lens: the picture is pushed across the mask's edges, by how fast green
//         changes there, so a ring bends what is behind it like a shockwave.
//
// The preview's shader (app/shaders/distort.frag) and Unity's do the same sums.
#pragma once

#include "vfx/editor/Picture.h"

namespace vfx::editor {

// How far the bending reaches, as a share of the picture's height, at full strength.
inline constexpr float kHazeReach = 0.010f;
inline constexpr float kLensReach = 0.06f;
// How far apart the lens looks across an edge, as a share of the height.
inline constexpr float kLensStep = 0.02f;

// The haze push at a point (x and y measured in picture heights, y down),
// in picture heights, for a mask strength of 1.
void hazeOffset(float x, float y, float seconds, float& dx, float& dy);

// Bends `scene` by `mask` (same size), as it is `seconds` into the effect.
void applyDistortion(Picture& scene, const Picture& mask, double seconds);

}  // namespace vfx::editor

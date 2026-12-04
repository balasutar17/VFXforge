// VFX Forge editor: toon fluid, particles melted into one hand-drawn shape.
//
// A 2D explosion drawn by hand is one flowing shape, not a cloud of dots: puffy
// lobes run into each other, it is coloured in flat bands (a hot core, the
// fire, dark smoke), the edges facing the blast keep a bright rim, dark burn
// holes open as it cools, and the cooling smoke wears away from the inside
// until only arches and wisps are left.
//
// A toon fluid layer is drawn in two steps:
//
//  1. Its particles are drawn as soft round dabs into a field
//     (SpritePass::FluidField): red adds up how much fluid is at each pixel,
//     green how hot it is (a particle's brightness is its heat).
//  2. Each pixel of the field becomes a colour here: it is fluid where the
//     dabs add up past a threshold, lumpy and higher where it has cooled; its
//     heat picks the band; noise opens burn holes; the edges whose outside
//     faces the middle of the blast get the rim colour.
//
// The preview's shader (app/shaders/fluid.frag) does the same sums. If you
// change one, change both.
#pragma once

#include <cstdint>
#include <vector>

#include "vfx/editor/Picture.h"
#include "vfx/editor/SpriteMesh.h"

namespace vfx::editor {

// How much the dabs must add up to before a pixel is fluid, before cooling.
inline constexpr float kFluidThreshold = 0.5f;
// Heat above which a pixel is the core colour, and above which the body.
inline constexpr float kFluidCoreHeat = 0.72f;
inline constexpr float kFluidBodyHeat = 0.38f;
// How much cooler the fluid is for each unit away from the blast's middle.
inline constexpr float kFluidHeatFalloff = 0.22f;
// How much cooler the fluid is at its outline, and how far in (as a multiple
// of the threshold density) that cooling reaches.
inline constexpr float kFluidEdgeCooling = 0.3f;
inline constexpr float kFluidEdgeReach = 2.2f;
// How far from the blast's middle (units) the wearing away starts first.
inline constexpr float kFluidHollowReach = 2.2f;

// Smooth noise, 0 to 1, about one bump a unit. Whole-number hashing in floats, so the
// shader gets exactly the same lumps.
float fluidNoise(float x, float y);

// One pixel. density and heatSum are the field's red and green there; gx and
// gy how fast density rises per pixel to the right and downward; px and py
// where the pixel is. Writes a colour premultiplied by its coverage (out[3]).
void fluidPixel(float density, float heatSum, float gx, float gy, float px, float py,
                const SpriteMesh::FluidLook& look, float out[4]);

// The field drawn with SpritePass::FluidField, as floats (four a pixel,
// red and green used), without any finishing.
std::vector<float> drawFluidField(const SpriteMesh& mesh, int width, int height);

// Lays the fluid over `scene` (same size), as fluidPixel colours it.
void composeFluid(Picture& scene, const std::vector<float>& field, const SpriteMesh::FluidLook& look);

}  // namespace vfx::editor

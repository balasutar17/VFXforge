// VFX Forge editor: lit particles, for smoke and clouds that look round.
//
// A particle has no surface, but how much of it there is does: thick in the
// middle of a puff of smoke, thin at its edges. Read as a height, that gives
// a slope at every pixel, and the slope says which way that bit of smoke
// faces. Facing the light it is bright, facing away it is in shadow, and
// the thin edges on the light's side glow as light shines through them. A
// second light from the opposite side can warm the underside, as fire does
// to an explosion's smoke.
//
// The same sums are written in app/shaders/sprite.frag and image.frag for
// the preview, and in unity/Shaders/VFXForgeParticle.shader. If you change
// one, change them all.
#pragma once

#include <algorithm>
#include <cmath>

namespace vfx::editor {

struct LightSetting {
    float strength = 0;     // 0 flat colour, 1 fully lit
    float angle = 2.18f;    // radians round the screen: 0 from the right, pi/2 from above
    float shadow = 0.35f;   // how bright the side away from the light is
    float rim = 0.25f;      // light through the thin edges
    float under = 0;        // the second light, from below
    float key[3] = {1, 1, 1};
    float underRgb[3] = {1, 0.2f, 0.02f};
};

// How far a lit surface leans for a given slope of coverage.
inline constexpr float kLightBump = 0.8f;
// How far light wraps round the shadow side, as it does in a cloud.
inline constexpr float kLightWrap = 0.6f;

// Lights a colour. cover is how much of the particle is at this pixel, 0
// to 1; gx and gy are how fast it rises toward the right and toward the top
// of the screen, per particle radius; bx and by are where the pixel is on
// the particle, seen as a ball: from its middle toward the right and the
// top of the screen, 1 at its edge.
inline void applyLight(float& r, float& g, float& b, float cover, float gx, float gy, float bx, float by,
                       const LightSetting& L) {
    if (!(L.strength > 0.0f)) {
        return;
    }
    // Round as a ball, with the shape's own lumps on it.
    const float bz = std::sqrt(std::max(0.0f, 1.0f - bx * bx - by * by));
    float nx = bx - gx * kLightBump, ny = by - gy * kLightBump, nz = bz + 0.35f;
    const float nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
    nx *= nl;
    ny *= nl;
    nz *= nl;
    float lx = std::cos(L.angle), ly = std::sin(L.angle), lz = 0.55f;
    const float ll = 1.0f / std::sqrt(lx * lx + ly * ly + lz * lz);
    lx *= ll;
    ly *= ll;
    lz *= ll;
    // Lit side: 1 where the smoke faces the viewer, more where it faces the light.
    const float key = std::min(1.6f, std::max(0.0f, nx * lx + ny * ly + nz * lz + kLightWrap) / (lz + kLightWrap));
    const float rim = L.rim * (1.0f - cover) * (1.0f - cover) * key;
    // The under light, from below, reaches only what faces down.
    const float facing = -ny;
    const float under = L.under * std::min(1.0f, std::max(0.0f, facing + 0.15f) / 1.15f);
    const float rgb[3] = {r, g, b};
    float out[3];
    for (int c = 0; c < 3; ++c) {
        const float light = L.shadow + (1.0f - L.shadow) * key * L.key[c] + rim * L.key[c] + under * L.underRgb[c];
        out[c] = rgb[c] * (1.0f + (light - 1.0f) * L.strength);
    }
    r = std::max(0.0f, out[0]);
    g = std::max(0.0f, out[1]);
    b = std::max(0.0f, out[2]);
}

}  // namespace vfx::editor

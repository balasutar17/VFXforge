// VFX Forge editor: light past full brightness burns to white.
//
// Stacked glowing particles add up past what a screen can show. Cut off at
// full, each colour clips on its own, so a pile of orange sparks turns flat
// yellow. A game engine drawing in HDR with tonemapping (as Unity does with
// Bloom and ACES) instead rolls the light smoothly toward white: a fireball's
// core burns white-hot while its edges stay orange.
//
// This does the same to colours as the screen shows them. Everything up to
// full brightness is left exactly as it is, so effects keep their colours.
// Past full, the colour keeps its hue at full brightness and the light it
// had to spare spills into the other channels, whitening it the further
// past full it went.
//
// The same sums are in app/shaders/tonemap.frag for the preview. If you
// change one, change both.
#pragma once

#include <algorithm>
#include <cmath>

namespace vfx::editor {

inline constexpr float kToneBurn = 0.8f;   // how quickly light past full whitens

inline void burnToWhite(float& r, float& g, float& b) {
    const float most = std::max({r, g, b});
    if (!(most > 1.0f)) {
        return;
    }
    r /= most;
    g /= most;
    b /= most;
    const float heat = 1.0f - std::exp(-(most - 1.0f) * kToneBurn);
    r += (1.0f - r) * heat;
    g += (1.0f - g) * heat;
    b += (1.0f - b) * heat;
}

}  // namespace vfx::editor

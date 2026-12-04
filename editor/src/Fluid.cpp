#include "vfx/editor/Fluid.h"

#include <algorithm>
#include <cmath>

namespace vfx::editor {

namespace {

// Whole numbers 0 to 288, by a permutation polynomial: every step stays a
// whole number well inside what a float holds exactly, so a shader without
// integer arithmetic (OpenGL ES 2) gets exactly the same lumps.
float wrap289(float x) { return x - 289.0f * std::floor((x + 0.5f) / 289.0f); }
float permute(float x) { return wrap289((x * 34.0f + 1.0f) * x); }

float hashCell(float i, float j) { return permute(wrap289(permute(wrap289(i)) + wrap289(j))) / 288.0f; }

float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

float fluidNoise(float x, float y) {
    const float fx = std::floor(x), fy = std::floor(y);
    const float u = smooth(x - fx), v = smooth(y - fy);
    const float a = hashCell(fx, fy), b = hashCell(fx + 1.0f, fy), c = hashCell(fx, fy + 1.0f),
                d = hashCell(fx + 1.0f, fy + 1.0f);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

void fluidPixel(float density, float heatSum, float gx, float gy, float px, float py,
                const SpriteMesh::FluidLook& look, float out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    if (!(density > 0.02f)) {
        return;
    }
    // Noise measured in the effect's own units round the blast's middle, so
    // zooming the view does not change the lumps.
    const float unit = std::max(look.unit, 1.0f);
    const float qx = (px - look.centreX) / unit, qy = (py - look.centreY) / unit;
    // How far the fluid has cooled: what wears it away. Its colour band is
    // also hottest in the middle of the blast, cooler toward its edges.
    const float own = std::clamp(heatSum / density, 0.0f, 1.0f);
    const float cool = 1.0f - own;
    const float heat = std::clamp(own - kFluidHeatFalloff * std::sqrt(qx * qx + qy * qy), 0.0f, 1.0f);
    const float lumps = fluidNoise(qx * 1.7f + 7.3f, qy * 1.7f + 3.1f);
    const float spots = fluidNoise(qx * 2.6f + 31.7f, qy * 2.6f + 11.9f);

    // Fluid where the dabs add up past a threshold: higher where it has cooled
    // (so smoke thins and wears away) and lumpy (so the edge looks drawn).
    // It wears away from the inside out: the middle of the blast first.
    const float inner = std::max(0.0f, 1.0f - std::sqrt(qx * qx + qy * qy) / kFluidHollowReach);
    const float threshold = kFluidThreshold * (1.0f + look.erode * (1.6f * cool * cool + 2.4f * cool * inner)) *
                            (1.0f + 0.7f * look.wobble * (lumps - 0.5f));
    const float slope = std::max(std::sqrt(gx * gx + gy * gy), 1e-4f);
    const float coverage = smoothstep(threshold - slope, threshold + slope, density);
    if (!(coverage > 0.0f)) {
        return;
    }

    // The band its heat puts it in. The thin fluid near its outline is
    // cooler, so each band is wrapped in the next one down, like a drawing.
    const float edge = 1.0f - smoothstep(threshold, threshold * kFluidEdgeReach, density);
    const float band = heat - kFluidEdgeCooling * edge;
    const float* colour = band > kFluidCoreHeat ? look.core : (band > kFluidBodyHeat ? look.body : look.smoke);
    // Burn holes: dark blotches that open as it cools, never in the core.
    if (heat <= kFluidCoreHeat && spots > 1.0f - look.holes * 1.3f * (1.0f - heat)) {
        colour = look.smoke;
    }
    // The rim: a band just inside the edges whose outside faces the blast's
    // middle (density rises inward, so the outside is against the slope).
    const float inside = 1.0f - smoothstep(threshold, threshold * (1.0f + 0.9f * look.rim), density);
    if (look.rim > 0.0f && inside > 0.5f && heat <= kFluidCoreHeat) {
        float cx = look.centreX - px, cy = look.centreY - py;
        const float cl = std::sqrt(cx * cx + cy * cy);
        if (cl > 1e-3f) {
            cx /= cl;
            cy /= cl;
            const float facing = (-gx * cx - gy * cy) / slope;
            if (facing > 0.2f) {
                colour = look.rimColor;
            }
        }
    }
    out[0] = colour[0] * coverage;
    out[1] = colour[1] * coverage;
    out[2] = colour[2] * coverage;
    out[3] = coverage;
}

void composeFluid(Picture& scene, const std::vector<float>& field, const SpriteMesh::FluidLook& look) {
    const int w = scene.width, h = scene.height;
    if (!look.on || w <= 2 || h <= 2 || field.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u) {
        return;
    }
    const auto at = [&](int x, int y) {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return field[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u];
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
            const float density = field[i * 4u];
            if (!(density > 0.02f)) {
                continue;
            }
            const float gx = 0.5f * (at(x + 1, y) - at(x - 1, y));
            const float gy = 0.5f * (at(x, y + 1) - at(x, y - 1));
            float c[4];
            fluidPixel(density, field[i * 4u + 1], gx, gy, static_cast<float>(x) + 0.5f,
                       static_cast<float>(y) + 0.5f, look, c);
            if (!(c[3] > 0.0f)) {
                continue;
            }
            // The fluid over what is there: premultiplied, back to straight colour.
            std::uint8_t* p = &scene.rgba[i * 4u];
            const float a = static_cast<float>(p[3]) / 255.0f;
            const float outA = c[3] + a * (1.0f - c[3]);
            for (int k = 0; k < 3; ++k) {
                const float under = static_cast<float>(p[k]) / 255.0f * a;
                const float mixed = c[k] + under * (1.0f - c[3]);
                const float straight = outA > 1e-4f ? mixed / outA : 0.0f;
                p[k] = static_cast<std::uint8_t>(std::lround(std::clamp(straight, 0.0f, 1.0f) * 255.0f));
            }
            p[3] = static_cast<std::uint8_t>(std::lround(std::clamp(outA, 0.0f, 1.0f) * 255.0f));
        }
    }
}

}  // namespace vfx::editor

#include "vfx/editor/Distortion.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vfx::editor {

void hazeOffset(float x, float y, float seconds, float& dx, float& dy) {
    // Ripples a few dozen to a picture's height, rising as hot air does.
    const float t = seconds;
    const float rise = y + 0.35f * t;
    dx = 0.6f * std::sin(38.0f * rise + 9.0f * t) + 0.4f * std::sin(51.0f * x - 7.0f * t);
    dy = 0.6f * std::sin(45.0f * x + 11.0f * t) + 0.4f * std::sin(29.0f * rise - 6.0f * t);
}

namespace {

// Bilinear sample of one channel, as 0 to 1.
float channel(const Picture& p, float x, float y, int c) {
    const int w = p.width, h = p.height;
    x = std::clamp(x, 0.0f, static_cast<float>(w - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(h - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    auto at = [&](int xi, int yi) { return p.pixel(xi, yi)[c] / 255.0f; };
    return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}

}  // namespace

void applyDistortion(Picture& scene, const Picture& mask, double seconds) {
    const int w = scene.width, h = scene.height;
    if (w <= 0 || h <= 0 || mask.width != w || mask.height != h) {
        return;
    }
    const float H = static_cast<float>(h);
    const float step = std::max(1.0f, kLensStep * H);
    const float t = static_cast<float>(seconds);
    const std::vector<std::uint8_t> source = scene.rgba;
    Picture from;
    from.width = w;
    from.height = h;
    from.rgba = source;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* m = mask.pixel(x, y);
            const float haze = std::min(1.0f, m[0] / 255.0f);
            // The lens looks a step either side, so it acts at the mask's edges.
            const float lensX = channel(mask, static_cast<float>(x) + step, static_cast<float>(y), 1) -
                                channel(mask, static_cast<float>(x) - step, static_cast<float>(y), 1);
            const float lensY = channel(mask, static_cast<float>(x), static_cast<float>(y) + step, 1) -
                                channel(mask, static_cast<float>(x), static_cast<float>(y) - step, 1);
            if (haze <= 0.0f && lensX == 0.0f && lensY == 0.0f) {
                continue;
            }
            float hx = 0, hy = 0;
            if (haze > 0.0f) {
                hazeOffset(static_cast<float>(x) / H, static_cast<float>(y) / H, t, hx, hy);
            }
            const float dx = (kHazeReach * haze * hx + kLensReach * 0.5f * lensX) * H;
            const float dy = (kHazeReach * haze * hy + kLensReach * 0.5f * lensY) * H;
            const float sx = static_cast<float>(x) - dx, sy = static_cast<float>(y) - dy;
            // Premultiplied, so see-through parts do not bleed their colour.
            const float a = channel(from, sx, sy, 3);
            std::uint8_t* out = &scene.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u];
            float sum[3] = {0, 0, 0};
            {
                const int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, w - 1);
                const int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, h - 1);
                const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
                const float fx = std::clamp(sx - std::floor(sx), 0.0f, 1.0f), fy = std::clamp(sy - std::floor(sy), 0.0f, 1.0f);
                const int xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
                const float ws[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
                for (int k = 0; k < 4; ++k) {
                    const std::uint8_t* p = from.pixel(xs[k], ys[k]);
                    const float pa = p[3] / 255.0f;
                    for (int c = 0; c < 3; ++c) {
                        sum[c] += ws[k] * p[c] / 255.0f * pa;
                    }
                }
            }
            for (int c = 0; c < 3; ++c) {
                const float v = a > 1e-5f ? sum[c] / a : 0.0f;
                out[c] = static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
            }
            out[3] = static_cast<std::uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
        }
    }
}

}  // namespace vfx::editor

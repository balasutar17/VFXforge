// Motion blur: drawing, not simulating, so it lives apart from the
// simulation (whose sources keep to maths that is the same on every machine).
#include <algorithm>
#include <cmath>

#include "vfx/Simulation.h"

namespace vfx {

int motionBlurSamples(const SpriteInstance& p, float shutter, float pixelsPerUnit) {
    if (!(shutter > 0.0f) || !(p.size > 0.0f) || !(p.a > 0.0f)) {
        return 1;
    }
    const float travel = std::sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz) * shutter;
    if (!std::isfinite(travel)) {
        return 1;
    }
    int n = 0;
    if (pixelsPerUnit > 0.0f) {
        // On screen: copies a pixel and a half apart, from 2 pixels of travel.
        const float pixels = travel * pixelsPerUnit;
        if (pixels < 2.0f) {
            return 1;
        }
        n = static_cast<int>(std::ceil(pixels / 1.5f)) + 1;
    } else {
        if (travel < p.size * (1.0f / 6.0f)) {
            return 1;
        }
        n = static_cast<int>(std::ceil(travel / (p.size * (1.0f / 3.0f)))) + 1;
    }
    n = n < 3 ? 3 : (n > 31 ? 31 : n);
    return n | 1;
}

void addMotionBlur(const RenderFrame& frame, RenderFrame& out,
                   const std::function<float(const SpriteInstance&)>& pixelsPerUnit) {
    out.step = frame.step;
    out.time = frame.time;
    out.flat = frame.flat;
    out.shutter = frame.shutter;
    out.instances.clear();
    out.batches.clear();
    const float shutter = frame.shutter;
    for (const RenderBatch& b : frame.batches) {
        const bool blurs = shutter > 0.0f && !(b.hold > 0.0f);
        // Light adds up, so each copy of an added layer gets a share of the
        // particle's strength. Paint covers, so each copy gets the opacity
        // that, laid S times over itself, gives back the particle's own.
        const bool adds = b.blend == BlendMode::Additive;
        RenderBatch copies = b;
        copies.trail = 0.0f;
        copies.blurCopies = true;
        copies.first = static_cast<std::uint32_t>(out.instances.size());
        copies.count = 0;
        if (blurs) {
            for (std::uint32_t i = 0; i < b.count; ++i) {
                const SpriteInstance& p = frame.instances[b.first + i];
                const int samples = motionBlurSamples(p, shutter, pixelsPerUnit ? pixelsPerUnit(p) : 0.0f);
                if (samples <= 1) {
                    continue;
                }
                const float a = adds ? p.a / static_cast<float>(samples)
                                     : 1.0f - std::pow(1.0f - std::min(p.a, 0.9999f), 1.0f / static_cast<float>(samples));
                const int middle = samples / 2;
                for (int k = 0; k < samples; ++k) {
                    if (k == middle) {
                        continue;
                    }
                    const float t = shutter * (static_cast<float>(k) / static_cast<float>(samples - 1) - 0.5f);
                    SpriteInstance c = p;
                    c.x += p.vx * t;
                    c.y += p.vy * t;
                    c.z += frame.flat ? 0.0f : p.vz * t;
                    c.a = a;
                    out.instances.push_back(c);
                    ++copies.count;
                }
            }
        }
        if (copies.count > 0) {
            out.batches.push_back(copies);
        }
        RenderBatch own = b;
        own.first = static_cast<std::uint32_t>(out.instances.size());
        for (std::uint32_t i = 0; i < b.count; ++i) {
            SpriteInstance p = frame.instances[b.first + i];
            const int samples = blurs ? motionBlurSamples(p, shutter, pixelsPerUnit ? pixelsPerUnit(p) : 0.0f) : 1;
            if (samples > 1) {
                p.a = adds ? p.a / static_cast<float>(samples)
                           : 1.0f - std::pow(1.0f - std::min(p.a, 0.9999f), 1.0f / static_cast<float>(samples));
            }
            out.instances.push_back(p);
        }
        out.batches.push_back(std::move(own));
    }
}

}  // namespace vfx

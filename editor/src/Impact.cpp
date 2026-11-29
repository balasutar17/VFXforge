#include "vfx/editor/Impact.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "vfx/DetMath.h"
#include "vfx/Program.h"
#include "vfx/editor/Picture.h"
#include "vfx/editor/Session.h"
#include "vfx/editor/SpriteMesh.h"

namespace vfx::editor {

namespace {

const Module* impactModule(const Layer& layer) {
    for (const Module& m : layer.modules) {
        if (m.type == "impact") {
            return &m;
        }
    }
    return nullptr;
}

template <class T>
T get(const Module& m, const char* key, T fallback) {
    const Value* v = m.find(key);
    const T* t = v ? std::get_if<T>(v) : nullptr;
    return t ? *t : fallback;
}

double finite(double v, double fallback) { return std::isfinite(v) ? v : fallback; }

}  // namespace

bool hasImpact(const Effect& effect) {
    for (const Layer& layer : effect.layers) {
        if (layer.enabled && impactModule(layer)) {
            return true;
        }
    }
    return false;
}

std::vector<ImpactEvent> impactEvents(const Effect& effect) {
    std::vector<ImpactEvent> events;
    for (const Layer& layer : effect.layers) {
        const Module* m = layer.enabled ? impactModule(layer) : nullptr;
        if (!m) {
            continue;
        }
        // The same layer timing and bursts the simulation (and a sound) use.
        const auto program = compileLayer(effect, layer);
        std::vector<double> times;
        if (get<std::string>(*m, "play", "start") == "bursts") {
            for (const BurstF& b : program->bursts) {
                if (b.count > 0 && b.time <= program->duration) {
                    times.push_back(program->start + b.time);
                }
            }
        } else if (program->duration > 0.0) {
            times.push_back(program->start);
        }
        const double delay = std::clamp(finite(get<double>(*m, "delay", 0.0), 0.0), -10.0, 10.0);
        for (std::size_t i = 0; i < times.size(); ++i) {
            ImpactEvent e;
            e.layer = layer.id;
            e.time = times[i] + delay;
            e.shake = static_cast<float>(std::clamp(finite(get<double>(*m, "shake", 0.15), 0.0), 0.0, 10.0));
            e.shakeTime = static_cast<float>(std::clamp(finite(get<double>(*m, "shakeTime", 0.35), 0.35), 0.01, 10.0));
            e.shakeSpeed = static_cast<float>(std::clamp(finite(get<double>(*m, "shakeSpeed", 22.0), 22.0), 1.0, 120.0));
            e.shakeTurn = static_cast<float>(std::clamp(finite(get<double>(*m, "shakeTurn", 1.0), 0.0), 0.0, 45.0));
            e.flash = static_cast<float>(std::clamp(finite(get<double>(*m, "flash", 0.0), 0.0), 0.0, 1.0));
            e.flashColor = get<Color>(*m, "flashColor", Color{1, 1, 1, 1});
            e.flashFrames = static_cast<int>(std::clamp<std::int64_t>(get<std::int64_t>(*m, "flashFrames", 2), 1, 30));
            e.flashBehind = get<std::string>(*m, "flashPlace", "behind") != "over";
            // Starting points of the waves: the same for the same effect,
            // different for every layer and every hit.
            std::uint64_t h = det::mix64(static_cast<std::uint64_t>(effect.seed) ^ (layer.id.value * 0x9E3779B97F4A7C15ull) ^
                                         (static_cast<std::uint64_t>(i) + 1) * 0xC2B2AE3D27D4EB4Full);
            for (float& p : e.phase) {
                h = det::mix64(h + 0x632BE59BD9B4E019ull);
                p = static_cast<float>(static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0));
            }
            events.push_back(e);
        }
    }
    std::stable_sort(events.begin(), events.end(),
                     [](const ImpactEvent& a, const ImpactEvent& b) { return a.time < b.time; });
    return events;
}

float shakeWave(float t, float speed, const float phase[3]) {
    constexpr float tau = 6.28318530718f;
    return 0.6f * std::sin(tau * (speed * t + phase[0])) + 0.3f * std::sin(tau * (1.73f * speed * t + phase[1])) +
           0.1f * std::sin(tau * (2.91f * speed * t + phase[2]));
}

CameraKick cameraKickAt(const Effect& effect, const std::vector<ImpactEvent>& events, double time) {
    CameraKick kick;
    if (events.empty() || !std::isfinite(time)) {
        return kick;
    }
    const double duration = effect.duration > 0.0 ? effect.duration : 0.01;
    const double rate = effect.frameRate > 0.0 ? effect.frameRate : 30.0;
    // In a loop, the impacts of this pass and the tail of the one before.
    std::vector<double> at{time};
    if (effect.loop == "loop") {
        const double inPass = std::fmod(std::max(0.0, time), duration);
        at = {inPass, inPass + duration};
    }
    for (const ImpactEvent& e : events) {
        for (const double now : at) {
            const double local = now - e.time;
            if (local < 0.0) {
                continue;
            }
            if (e.shake > 0.0f && local < e.shakeTime) {
                // Strongest at once, dying away as the square of what is left.
                const float left = 1.0f - static_cast<float>(local) / e.shakeTime;
                const float amount = left * left;
                const float t = static_cast<float>(local);
                kick.x += e.shake * amount * shakeWave(t, e.shakeSpeed, e.phase);
                kick.y += e.shake * amount * shakeWave(t, e.shakeSpeed, e.phase + 3);
                kick.roll += e.shakeTurn * amount * shakeWave(t, e.shakeSpeed, e.phase + 6);
            }
            if (e.flash > 0.0f) {
                // Whole frames: full on the first, gone after the last.
                const int frame = static_cast<int>(std::floor(local * rate + 1e-6));
                if (frame < e.flashFrames) {
                    const float strength = e.flash * (1.0f - static_cast<float>(frame) / static_cast<float>(e.flashFrames));
                    if (strength > kick.flash.a) {
                        kick.flash = Color{e.flashColor.r, e.flashColor.g, e.flashColor.b, strength};
                        kick.flashBehind = e.flashBehind;
                    }
                }
            }
        }
    }
    return kick;
}

float pixelsPerUnitAtMiddle(const View& view, bool flat) {
    if (!(view.height > 0.0f)) {
        return 0.0f;
    }
    if (flat) {
        return view.unitsHigh > 0.0f ? view.height / view.unitsHigh : 0.0f;
    }
    const float half = std::tan(std::clamp(view.fieldOfView, 1.0f, 170.0f) * 0.5f * 3.14159265f / 180.0f);
    return view.distance > 0.0f ? view.height / (2.0f * view.distance * half) : 0.0f;
}

void applyCameraKick(Picture& picture, const CameraKick& kick, float pixelsPerUnit, bool transparent,
                     const Color& background) {
    const int w = picture.width, h = picture.height;
    if (w <= 0 || h <= 0) {
        return;
    }
    // Straight colour in, straight colour out; mixing is done premultiplied.
    auto at = [&](int x, int y) { return &picture.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u]; };
    const float bgA = transparent ? 0.0f : 1.0f;
    const float bg[3] = {static_cast<float>(background.r), static_cast<float>(background.g), static_cast<float>(background.b)};
    const float dx = kick.x * pixelsPerUnit, dy = -kick.y * pixelsPerUnit;
    if (dx != 0.0f || dy != 0.0f || kick.roll != 0.0f) {
        // The world moves one way when the camera is thrown the other; what
        // matters is that it moves. Each pixel samples where it came from.
        const std::vector<std::uint8_t> source = picture.rgba;
        const float c = std::cos(kick.roll * 3.14159265f / 180.0f), s = std::sin(kick.roll * 3.14159265f / 180.0f);
        const float mx = 0.5f * static_cast<float>(w), my = 0.5f * static_cast<float>(h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float px = static_cast<float>(x) + 0.5f - mx - dx, py = static_cast<float>(y) + 0.5f - my - dy;
                const float sx = c * px + s * py + mx - 0.5f, sy = -s * px + c * py + my - 0.5f;
                const int x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
                const float fx = sx - static_cast<float>(x0), fy = sy - static_cast<float>(y0);
                float sum[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; ++k) {
                    const int xi = x0 + (k & 1), yi = y0 + (k >> 1);
                    const float wgt = ((k & 1) ? fx : 1.0f - fx) * ((k >> 1) ? fy : 1.0f - fy);
                    float a, r, g, b;
                    if (xi < 0 || yi < 0 || xi >= w || yi >= h) {
                        a = bgA;
                        r = bg[0]; g = bg[1]; b = bg[2];
                    } else {
                        const std::uint8_t* p = &source[(static_cast<std::size_t>(yi) * static_cast<std::size_t>(w) + static_cast<std::size_t>(xi)) * 4u];
                        a = p[3] / 255.0f;
                        r = p[0] / 255.0f; g = p[1] / 255.0f; b = p[2] / 255.0f;
                    }
                    sum[0] += wgt * r * a;
                    sum[1] += wgt * g * a;
                    sum[2] += wgt * b * a;
                    sum[3] += wgt * a;
                }
                std::uint8_t* out = at(x, y);
                const float a = sum[3];
                for (int ch = 0; ch < 3; ++ch) {
                    const float v = a > 1e-6f ? sum[ch] / a : 0.0f;
                    out[ch] = static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
                }
                out[3] = static_cast<std::uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    const float f = static_cast<float>(std::clamp(kick.flash.a, 0.0, 1.0));
    if (f <= 0.0f) {
        return;
    }
    // The flash colour is kept in linear light; pictures hold screen colour.
    const float fc[3] = {static_cast<float>(std::clamp(linearToSrgb(kick.flash.r), 0.0, 1.0)),
                         static_cast<float>(std::clamp(linearToSrgb(kick.flash.g), 0.0, 1.0)),
                         static_cast<float>(std::clamp(linearToSrgb(kick.flash.b), 0.0, 1.0))};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* p = at(x, y);
            const float a = p[3] / 255.0f;
            float r = p[0] / 255.0f * a, g = p[1] / 255.0f * a, b = p[2] / 255.0f * a;  // premultiplied
            float outA;
            if (kick.flashBehind) {
                // The flash fills in behind what is drawn: what is drawn stays on top.
                outA = a + f * (1.0f - a);
                r += fc[0] * f * (1.0f - a);
                g += fc[1] * f * (1.0f - a);
                b += fc[2] * f * (1.0f - a);
            } else {
                outA = f + a * (1.0f - f);
                r = fc[0] * f + r * (1.0f - f);
                g = fc[1] * f + g * (1.0f - f);
                b = fc[2] * f + b * (1.0f - f);
            }
            const float inv = outA > 1e-6f ? 1.0f / outA : 0.0f;
            p[0] = static_cast<std::uint8_t>(std::lround(std::clamp(r * inv, 0.0f, 1.0f) * 255.0f));
            p[1] = static_cast<std::uint8_t>(std::lround(std::clamp(g * inv, 0.0f, 1.0f) * 255.0f));
            p[2] = static_cast<std::uint8_t>(std::lround(std::clamp(b * inv, 0.0f, 1.0f) * 255.0f));
            p[3] = static_cast<std::uint8_t>(std::lround(std::clamp(outA, 0.0f, 1.0f) * 255.0f));
        }
    }
}

void flattenOnto(Picture& picture, const Color& background) {
    const float bg[3] = {static_cast<float>(background.r), static_cast<float>(background.g), static_cast<float>(background.b)};
    for (std::size_t i = 0; i + 3 < picture.rgba.size(); i += 4) {
        const float a = picture.rgba[i + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) {
            const float v = picture.rgba[i + static_cast<std::size_t>(c)] / 255.0f * a + bg[c] * (1.0f - a);
            picture.rgba[i + static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        }
        picture.rgba[i + 3] = 255;
    }
}

}  // namespace vfx::editor

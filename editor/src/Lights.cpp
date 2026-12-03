#include "vfx/editor/Lights.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "vfx/DetMath.h"
#include "vfx/Program.h"

namespace vfx::editor {

namespace {

const Module* lightModule(const Layer& layer) {
    for (const Module& m : layer.modules) {
        if (m.type == "light") {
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

bool hasLights(const Effect& effect) {
    for (const Layer& layer : effect.layers) {
        if (layer.enabled && lightModule(layer)) {
            return true;
        }
    }
    return false;
}

std::vector<LightSource> lightSources(const Effect& effect) {
    std::vector<LightSource> out;
    for (const Layer& layer : effect.layers) {
        const Module* m = layer.enabled ? lightModule(layer) : nullptr;
        if (!m) {
            continue;
        }
        const auto program = compileLayer(effect, layer);
        LightSource s;
        s.layer = layer.id;
        const std::string play = get<std::string>(*m, "play", "start");
        const double delay = std::clamp(finite(get<double>(*m, "delay", 0.0), 0.0), -10.0, 10.0);
        s.steady = play == "steady";
        if (s.steady) {
            s.on = program->start + delay;
            s.off = program->start + program->duration + delay;
        } else if (play == "bursts") {
            for (const BurstF& b : program->bursts) {
                if (b.count > 0 && b.time <= program->duration) {
                    s.flashes.push_back(program->start + b.time + delay);
                }
            }
        } else if (program->duration > 0.0) {
            s.flashes.push_back(program->start + delay);
        }
        s.color = get<Color>(*m, "lightColor", Color{1, 0.45, 0.12, 1});
        s.intensity = static_cast<float>(std::clamp(finite(get<double>(*m, "intensity", 2.0), 0.0), 0.0, 20.0));
        s.radius = static_cast<float>(std::clamp(finite(get<double>(*m, "radius", 4.0), 4.0), 0.05, 1000.0));
        s.fade = static_cast<float>(std::clamp(finite(get<double>(*m, "fade", 0.4), 0.4), 0.01, 30.0));
        s.flicker = static_cast<float>(std::clamp(finite(get<double>(*m, "flicker", 0.15), 0.0), 0.0, 1.0));
        s.height = static_cast<float>(std::clamp(finite(get<double>(*m, "height", 0.5), 0.5), -100.0, 100.0));
        std::uint64_t h = det::mix64(static_cast<std::uint64_t>(effect.seed) ^ (layer.id.value * 0xD6E8FEB86659FD93ull));
        for (float& p : s.phase) {
            h = det::mix64(h + 0x632BE59BD9B4E019ull);
            p = static_cast<float>(static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0));
        }
        s.offset[0] = program->offsetX;
        s.offset[1] = program->offsetY;
        s.offset[2] = program->offsetZ;
        s.track[0] = program->tracks[kChannelX];
        s.track[1] = program->tracks[kChannelY];
        s.track[2] = program->tracks[kChannelZ];
        s.layerStart = program->start;
        out.push_back(std::move(s));
    }
    return out;
}

float flashEnvelope(double local, float fade) {
    constexpr double rise = 0.03;
    if (local < 0.0) {
        return 0.0f;
    }
    if (local < rise) {
        return static_cast<float>(local / rise);
    }
    const double left = 1.0 - (local - rise) / std::max(0.01, static_cast<double>(fade));
    return left > 0.0 ? static_cast<float>(left * left) : 0.0f;
}

float flickerAt(double t, float flicker, const float phase[3]) {
    constexpr double tau = 6.283185307179586;
    const double n = 0.5 * std::sin(tau * (7.3 * t + phase[0])) + 0.3 * std::sin(tau * (13.1 * t + phase[1])) +
                     0.2 * std::sin(tau * (23.7 * t + phase[2]));
    return static_cast<float>(std::max(0.0, 1.0 + 0.5 * flicker * n));
}

float lightFalloff(float distance, float radius) {
    if (!(radius > 0.0f)) {
        return 0.0f;
    }
    const float q = 1.0f - (distance * distance) / (radius * radius);
    return q > 0.0f ? q * q : 0.0f;
}

std::vector<LightNow> lightsAt(const Effect& effect, const std::vector<LightSource>& sources, double time) {
    std::vector<LightNow> out;
    if (sources.empty() || !std::isfinite(time)) {
        return out;
    }
    const double duration = effect.duration > 0.0 ? effect.duration : 0.01;
    const bool loop = effect.loop == "loop";
    const double inPass = loop ? std::fmod(std::max(0.0, time), duration) : time;
    for (const LightSource& s : sources) {
        float strength = 0.0f;
        if (s.steady) {
            // On while the layer lasts, coming up quickly and fading after.
            const auto steadyAt = [&](double now) {
                if (now < s.on) {
                    return 0.0f;
                }
                const float up = static_cast<float>(std::min(1.0, (now - s.on) / 0.08));
                return now <= s.off ? up : flashEnvelope(now - s.off + 0.03, s.fade);
            };
            strength = steadyAt(inPass);
            if (loop) {
                strength = std::max(strength, steadyAt(inPass + duration));
            }
            strength *= flickerAt(time, s.flicker, s.phase);
        } else {
            for (const double at : s.flashes) {
                strength = std::max(strength, flashEnvelope(inPass - at, s.fade));
                if (loop) {
                    strength = std::max(strength, flashEnvelope(inPass + duration - at, s.fade));
                }
            }
            if (s.flicker > 0.0f) {
                strength *= flickerAt(time, s.flicker, s.phase);
            }
        }
        strength *= s.intensity;
        if (strength < 0.01f) {
            continue;
        }
        // At the emitter: its own position and its keyed movement now.
        const double layerTime = inPass - s.layerStart;
        LightNow l;
        l.layer = s.layer;
        l.x = s.offset[0] + static_cast<float>(evalTrack(s.track[0], layerTime, 0.0));
        l.y = s.offset[1] + static_cast<float>(evalTrack(s.track[1], layerTime, 0.0));
        l.z = s.offset[2] + static_cast<float>(evalTrack(s.track[2], layerTime, 0.0)) + s.height;
        l.strength = strength;
        l.r = static_cast<float>(s.color.r) * strength;
        l.g = static_cast<float>(s.color.g) * strength;
        l.b = static_cast<float>(s.color.b) * strength;
        l.radius = s.radius;
        out.push_back(l);
    }
    return out;
}

}  // namespace vfx::editor

// VFX Forge core: keyframes on the effect's timeline (see Keyframes.h).
//
// Only plain arithmetic and a fixed number of halvings, so a track reads
// the same on every machine and the simulation stays repeatable.
#include "vfx/Keyframes.h"

#include <algorithm>
#include <cmath>

namespace vfx {

const std::vector<KeyChannel>& keyframeChannels() {
    static const std::vector<KeyChannel> channels{
        {"x", "Position X", "Moves the emitter across: new particles are born where it is, so a moving emitter leaves a trail.",
         0.0, -1000.0, 1000.0, false, false},
        {"y", "Position Y", "Moves the emitter up and down.", 0.0, -1000.0, 1000.0, false, false},
        {"z", "Position Z", "Moves the emitter toward or away from the camera.", 0.0, -1000.0, 1000.0, false, true},
        {"turn", "Turn", "Turns the emitter's shape and direction, in degrees, so a spray can sweep round.", 0.0,
         -36000.0, 36000.0, false, false},
        {"emission", "Emission", "How much the layer releases: its rate and its bursts, as a share of what is set.",
         1.0, 0.0, 50.0, true, false},
        {"speed", "Speed", "How fast new particles set off, as a share of their speed.", 1.0, 0.0, 50.0, true, false},
        {"size", "Size", "How big new particles are born, as a share of their size.", 1.0, 0.0, 50.0, true, false},
        {"opacity", "Opacity", "How see-through the whole layer is now: every particle on screen fades together.", 1.0,
         0.0, 1.0, true, false},
        {"glow", "Glow", "How brightly the whole layer glows now, as a share of its glow.", 1.0, 0.0, 50.0, true, false},
    };
    return channels;
}

const KeyChannel* findChannel(std::string_view key) {
    for (const auto& c : keyframeChannels()) {
        if (key == c.key) {
            return &c;
        }
    }
    return nullptr;
}

int channelIndex(std::string_view key) {
    const auto& all = keyframeChannels();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (key == all[i].key) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

namespace {

struct Segment {
    bool hold = false;
    bool straight = false;
    double x0, y0, x1, y1, x2, y2, x3, y3;
};

Segment segment(const Keyframe& a, const Keyframe& b) {
    Segment s{};
    s.x0 = a.time;
    s.y0 = a.value;
    s.x3 = b.time;
    s.y3 = b.value;
    if (a.out == KeyInterp::Hold) {
        s.hold = true;
        return s;
    }
    const bool outCurve = a.out == KeyInterp::Bezier;
    const bool inCurve = b.in == KeyInterp::Bezier;
    if (!outCurve && !inCurve) {
        s.straight = true;
        return s;
    }
    const double dt = b.time - a.time;
    const double slope = dt > 0.0 ? (b.value - a.value) / dt : 0.0;
    // A straight side still has a handle, on the line between the keys, so a
    // curve that is eased at one end only runs true at the other.
    const double outSpeed = outCurve ? a.outSpeed : slope;
    const double outReach = outCurve ? a.outInfluence : 1.0 / 3.0;
    const double inSpeed = inCurve ? b.inSpeed : slope;
    const double inReach = inCurve ? b.inInfluence : 1.0 / 3.0;
    s.x1 = a.time + outReach * dt;
    s.y1 = a.value + outSpeed * outReach * dt;
    s.x2 = b.time - inReach * dt;
    s.y2 = b.value - inSpeed * inReach * dt;
    return s;
}

double bezier(double p0, double p1, double p2, double p3, double s) {
    const double r = 1.0 - s;
    return r * r * r * p0 + 3.0 * r * r * s * p1 + 3.0 * r * s * s * p2 + s * s * s * p3;
}

double evalSegment(const Segment& s, double time) {
    if (s.hold) {
        return s.y0;
    }
    const double dt = s.x3 - s.x0;
    if (!(dt > 0.0)) {
        return s.y3;
    }
    if (s.straight) {
        return s.y0 + (s.y3 - s.y0) * ((time - s.x0) / dt);
    }
    // With influences between 0 and 1 the curve never doubles back in time,
    // so halving finds the one place along it that is at `time`.
    double lo = 0.0, hi = 1.0;
    for (int i = 0; i < 40; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (bezier(s.x0, s.x1, s.x2, s.x3, mid) < time) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return bezier(s.y0, s.y1, s.y2, s.y3, 0.5 * (lo + hi));
}

}  // namespace

double evalTrack(const std::vector<Keyframe>& keys, double time, double resting) {
    if (keys.empty()) {
        return resting;
    }
    if (!(time > keys.front().time)) {
        return keys.front().value;
    }
    if (!(time < keys.back().time)) {
        return keys.back().value;
    }
    // The stretch the moment falls in.
    std::size_t lo = 0, hi = keys.size() - 1;
    while (hi - lo > 1) {
        const std::size_t mid = (lo + hi) / 2;
        if (keys[mid].time <= time) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return evalSegment(segment(keys[lo], keys[hi]), time);
}

void trackRange(const std::vector<Keyframe>& keys, double& low, double& high) {
    if (keys.empty()) {
        low = high = 0.0;
        return;
    }
    low = high = keys.front().value;
    for (std::size_t k = 0; k < keys.size(); ++k) {
        low = std::min(low, keys[k].value);
        high = std::max(high, keys[k].value);
        if (k + 1 < keys.size()) {
            const Segment s = segment(keys[k], keys[k + 1]);
            if (!s.hold && !s.straight) {
                for (int i = 1; i < 64; ++i) {
                    const double v = bezier(s.y0, s.y1, s.y2, s.y3, i / 64.0);
                    low = std::min(low, v);
                    high = std::max(high, v);
                }
            }
        }
    }
}

std::vector<Keyframe> tidyKeys(std::vector<Keyframe> keys) {
    std::vector<Keyframe> kept;
    kept.reserve(keys.size());
    for (Keyframe k : keys) {
        if (!std::isfinite(k.time) || !std::isfinite(k.value)) {
            continue;
        }
        if (!std::isfinite(k.inSpeed)) k.inSpeed = 0.0;
        if (!std::isfinite(k.outSpeed)) k.outSpeed = 0.0;
        const auto reach = [](double v) { return std::isfinite(v) ? std::clamp(v, 0.01, 1.0) : 1.0 / 3.0; };
        k.inInfluence = reach(k.inInfluence);
        k.outInfluence = reach(k.outInfluence);
        if (k.in == KeyInterp::Hold) {
            k.in = KeyInterp::Linear;  // a hold is how a key leaves, never how it arrives
        }
        kept.push_back(k);
    }
    // In time order; of two keys at one moment the later in the list wins.
    std::stable_sort(kept.begin(), kept.end(), [](const Keyframe& a, const Keyframe& b) { return a.time < b.time; });
    std::vector<Keyframe> out;
    out.reserve(kept.size());
    for (const Keyframe& k : kept) {
        if (!out.empty() && std::fabs(out.back().time - k.time) < 1e-6) {
            out.back() = k;
        } else {
            out.push_back(k);
        }
    }
    if (out.size() > kMaxKeysPerTrack) {
        out.resize(kMaxKeysPerTrack);
    }
    return out;
}

void applyEase(std::vector<Keyframe>& keys, std::size_t i, KeyEase ease) {
    if (i >= keys.size()) {
        return;
    }
    Keyframe& k = keys[i];
    switch (ease) {
        case KeyEase::Linear:
            k.in = k.out = KeyInterp::Linear;
            break;
        case KeyEase::Ease:
            k.in = k.out = KeyInterp::Bezier;
            k.inSpeed = k.outSpeed = 0.0;
            k.inInfluence = k.outInfluence = 1.0 / 3.0;
            break;
        case KeyEase::EaseIn:
            k.in = KeyInterp::Bezier;
            k.inSpeed = 0.0;
            k.inInfluence = 1.0 / 3.0;
            break;
        case KeyEase::EaseOut:
            k.out = KeyInterp::Bezier;
            k.outSpeed = 0.0;
            k.outInfluence = 1.0 / 3.0;
            break;
        case KeyEase::Hold:
            k.out = KeyInterp::Hold;
            break;
        case KeyEase::Smooth: {
            double slope = 0.0;
            if (i > 0 && i + 1 < keys.size()) {
                const double dt = keys[i + 1].time - keys[i - 1].time;
                slope = dt > 0.0 ? (keys[i + 1].value - keys[i - 1].value) / dt : 0.0;
                // A peak or a dip eases to a stop instead of swinging past.
                const double before = keys[i].value - keys[i - 1].value;
                const double after = keys[i + 1].value - keys[i].value;
                if (before * after <= 0.0) {
                    slope = 0.0;
                }
            }
            k.in = k.out = KeyInterp::Bezier;
            k.inSpeed = k.outSpeed = slope;
            k.inInfluence = k.outInfluence = 1.0 / 3.0;
            break;
        }
    }
}

KeyEase easeFromName(std::string_view name) {
    if (name == "ease") return KeyEase::Ease;
    if (name == "easeIn") return KeyEase::EaseIn;
    if (name == "easeOut") return KeyEase::EaseOut;
    if (name == "hold") return KeyEase::Hold;
    if (name == "smooth") return KeyEase::Smooth;
    return KeyEase::Linear;
}

const char* easeName(KeyEase ease) {
    switch (ease) {
        case KeyEase::Linear: return "linear";
        case KeyEase::Ease: return "ease";
        case KeyEase::EaseIn: return "easeIn";
        case KeyEase::EaseOut: return "easeOut";
        case KeyEase::Hold: return "hold";
        case KeyEase::Smooth: return "smooth";
    }
    return "linear";
}

bool curveHandles(const std::vector<Keyframe>& keys, std::size_t i, double& t1, double& v1, double& t2, double& v2) {
    if (i + 1 >= keys.size()) {
        return false;
    }
    const Segment s = segment(keys[i], keys[i + 1]);
    if (s.hold || s.straight) {
        return false;
    }
    t1 = s.x1;
    v1 = s.y1;
    t2 = s.x2;
    v2 = s.y2;
    return true;
}

}  // namespace vfx

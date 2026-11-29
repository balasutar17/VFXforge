#include <catch2/catch_amalgamated.hpp>

#include <cmath>
#include <vector>

#include "sim_helpers.h"
#include "vfx/Command.h"
#include "vfx/Document.h"
#include "vfx/Keyframes.h"
#include "vfx/Serialize.h"

using namespace vfx;
using namespace testing;

namespace {

Keyframe key(double t, double v) {
    Keyframe k;
    k.time = t;
    k.value = v;
    return k;
}

double meanX(const Simulation& sim) {
    const ParticleView v = sim.particles(0);
    double sum = 0.0;
    for (std::uint32_t i = 0; i < v.count; ++i) {
        sum += v.x[i];
    }
    return v.count ? sum / v.count : 0.0;
}

}  // namespace

TEST_CASE("A track runs straight between keys and holds before and after them", "[keyframes]") {
    const std::vector<Keyframe> keys{key(0.5, 0.0), key(1.5, 10.0)};
    CHECK(evalTrack(keys, 0.0) == 0.0);
    CHECK(evalTrack(keys, 1.0) == Catch::Approx(5.0));
    CHECK(evalTrack(keys, 9.0) == 10.0);
    CHECK(evalTrack({}, 1.0, 3.0) == 3.0);
}

TEST_CASE("Ease slows into and out of keys; hold jumps; smooth passes through", "[keyframes]") {
    std::vector<Keyframe> keys{key(0.0, 0.0), key(1.0, 1.0)};
    applyEase(keys, 0, KeyEase::Ease);
    applyEase(keys, 1, KeyEase::Ease);
    // Slow at both ends, half way at the middle, and never past the keys.
    CHECK(evalTrack(keys, 0.1) < 0.1);
    CHECK(evalTrack(keys, 0.9) > 0.9);
    CHECK(evalTrack(keys, 0.5) == Catch::Approx(0.5).margin(1e-6));
    double low = 0, high = 0;
    trackRange(keys, low, high);
    CHECK(low >= 0.0);
    CHECK(high <= 1.0);

    // Ease out only: slow to leave, arriving at full speed.
    std::vector<Keyframe> out{key(0.0, 0.0), key(1.0, 1.0)};
    applyEase(out, 0, KeyEase::EaseOut);
    CHECK(evalTrack(out, 0.1) < 0.1);
    CHECK(evalTrack(out, 0.5) < 0.5);

    std::vector<Keyframe> hold{key(0.0, 2.0), key(1.0, 7.0)};
    applyEase(hold, 0, KeyEase::Hold);
    CHECK(evalTrack(hold, 0.99) == 2.0);
    CHECK(evalTrack(hold, 1.0) == 7.0);

    // Smooth through a middle key on the way up: no stop there.
    std::vector<Keyframe> smooth{key(0.0, 0.0), key(1.0, 1.0), key(2.0, 2.0)};
    applyEase(smooth, 1, KeyEase::Smooth);
    CHECK(smooth[1].inSpeed == Catch::Approx(1.0));
    CHECK(evalTrack(smooth, 0.95) == Catch::Approx(0.95).margin(0.02));
    // A peak eases to a stop instead of swinging past.
    std::vector<Keyframe> peak{key(0.0, 0.0), key(1.0, 1.0), key(2.0, 0.0)};
    applyEase(peak, 1, KeyEase::Smooth);
    CHECK(peak[1].outSpeed == 0.0);

    double t1 = 0, v1 = 0, t2 = 0, v2 = 0;
    CHECK(curveHandles(keys, 0, t1, v1, t2, v2));
    CHECK(t1 == Catch::Approx(1.0 / 3.0));
    CHECK(v1 == 0.0);
    CHECK_FALSE(curveHandles(hold, 0, t1, v1, t2, v2));
}

TEST_CASE("Tidying sorts keys, keeps one per moment and repairs bad numbers", "[keyframes]") {
    std::vector<Keyframe> keys{key(1.0, 1.0), key(0.0, 0.0), key(1.0, 5.0), key(NAN, 2.0)};
    keys[1].outInfluence = 7.0;
    const auto tidy = tidyKeys(keys);
    REQUIRE(tidy.size() == 2);
    CHECK(tidy[0].time == 0.0);
    CHECK(tidy[0].outInfluence == 1.0);
    CHECK(tidy[1].value == 5.0);
}

TEST_CASE("Keyframes survive a save and load, and files without them are unchanged", "[keyframes]") {
    Effect effect = oneLayer();
    const std::string plain = writeEffect(effect);
    CHECK(plain.find("keyframes") == std::string::npos);

    std::vector<Keyframe> keys{key(0.0, -2.0), key(1.0, 2.0), key(1.5, 0.0)};
    applyEase(keys, 1, KeyEase::Ease);
    applyEase(keys, 2, KeyEase::Hold);
    effect.layers[0].tracks.push_back(Track{"x", keys});
    effect.layers[0].tracks.push_back(Track{"opacity", {key(0.0, 1.0), key(2.0, 0.0)}});
    const std::string text = writeEffect(effect);
    auto loaded = readEffect(text);
    REQUIRE(loaded);
    CHECK_FALSE(loaded.value().repaired);
    REQUIRE(loaded.value().effect.layers[0].tracks.size() == 2);
    CHECK(loaded.value().effect.layers[0].tracks[0] == effect.layers[0].tracks[0]);
    CHECK(writeEffect(loaded.value().effect) == text);
}

TEST_CASE("Setting keyframes is one undoable command", "[keyframes]") {
    Document document(oneLayer());
    const Id layer = document.effect().layers[0].id;
    SetTrackCommand add(layer, "y", {key(1.0, 3.0), key(0.0, 1.0)});
    REQUIRE(add.apply(document));
    const Track* t = findTrack(document.effect().layers[0], "y");
    REQUIRE(t);
    CHECK(t->keys.front().time == 0.0);  // put in order on the way in

    SetTrackCommand clear(layer, "y", {});
    REQUIRE(clear.apply(document));
    CHECK(document.effect().layers[0].tracks.empty());
    clear.revert(document);
    CHECK(findTrack(document.effect().layers[0], "y"));
    add.revert(document);
    CHECK(document.effect().layers[0].tracks.empty());

    SetTrackCommand wrong(layer, "colour", {key(0.0, 1.0)});
    CHECK_FALSE(wrong.apply(document));
}

TEST_CASE("A keyed emitter position leaves a trail, read at each particle's birth", "[keyframes][simulation]") {
    Effect effect = oneLayer();
    Layer& layer = effect.layers[0];
    put(layer, "emission", "rate", constant(200));
    put(layer, "initial", "lifetime", constant(10));
    put(layer, "initial", "speed", constant(0));
    const auto before = simulate(effect, stepsFor(1.0));
    const double still = meanX(before);

    layer.tracks.push_back(Track{"x", {key(0.0, 0.0), key(1.0, 4.0)}});
    const auto early = simulate(effect, stepsFor(0.25));
    const auto later = simulate(effect, stepsFor(1.0));
    // Born along the way: the average is about half the distance travelled.
    CHECK(meanX(later) - still == Catch::Approx(2.0).margin(0.15));
    CHECK(meanX(early) - still < 0.6);
    // Every particle born before the emitter moved on stays where it was born.
    const ParticleView v = later.particles(0);
    float most = -1e9f, least = 1e9f;
    for (std::uint32_t i = 0; i < v.count; ++i) {
        most = std::max(most, v.x[i]);
        least = std::min(least, v.x[i]);
    }
    CHECK(most - least > 3.0f);
}

TEST_CASE("Keyed emission, size and opacity change what is released and drawn", "[keyframes][simulation]") {
    Effect effect = oneLayer();
    Layer& layer = effect.layers[0];
    put(layer, "emission", "rate", constant(100));
    put(layer, "initial", "lifetime", constant(10));
    const auto plain = simulate(effect, stepsFor(1.0));

    layer.tracks.push_back(Track{"emission", {key(0.0, 2.0)}});
    const auto doubled = simulate(effect, stepsFor(1.0));
    CHECK(doubled.aliveCount() == Catch::Approx(2.0 * plain.aliveCount()).margin(3));

    layer.tracks.clear();
    put(layer, "emission", "rate", constant(0));
    put(layer, "emission", "bursts", Value(BurstList{{{0.0, 10}, {0.5, 10}}}));
    layer.tracks.push_back(Track{"emission", {key(0.0, 1.0), key(0.5, 3.0)}});
    CHECK(simulate(effect, stepsFor(1.0)).aliveCount() == 40u);

    layer.tracks.clear();
    put(layer, "emission", "bursts", Value(BurstList{{{0.0, 50}}}));
    const auto normal = simulate(effect, 3);
    layer.tracks.push_back(Track{"size", {key(0.0, 3.0)}});
    Simulation keyed(compileEffect(effect));
    keyed.seek(3);
    CHECK(keyed.particles(0).size[0] == Catch::Approx(3.0f * normal.particles(0).size[0]));

    // Opacity fades the whole layer as it is now, on top of its own fading.
    Simulation unkeyed(compileEffect(effect));
    unkeyed.seek(stepsFor(0.5));
    layer.tracks.push_back(Track{"opacity", {key(0.0, 1.0), key(1.0, 0.0)}});
    Simulation faded(compileEffect(effect));
    faded.seek(stepsFor(0.5));
    RenderFrame a, b;
    unkeyed.extract(a);
    faded.extract(b);
    REQUIRE(!a.instances.empty());
    CHECK(b.instances[0].a == Catch::Approx(0.5f * a.instances[0].a).margin(1e-4));
    CHECK(b.instances[0].size == a.instances[0].size);
}

TEST_CASE("An effect with no keyframes simulates exactly as before", "[keyframes][simulation]") {
    Effect effect = oneLayer();
    put(effect.layers[0], "emission", "rate", constant(120));
    const auto a = simulate(effect, 90);
    // A track on a channel 2D ignores leaves it alone too.
    effect.layers[0].tracks.push_back(Track{"z", {key(0.0, 5.0)}});
    const auto b = simulate(effect, 90);
    CHECK(a.stateHash() == b.stateHash());
}

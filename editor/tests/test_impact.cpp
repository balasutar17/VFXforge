// Camera impacts: a shake that dies away and an impact flash that lasts a
// few whole frames, on the preview's clock and in exported frames.
#include <catch2/catch_amalgamated.hpp>

#include <cmath>
#include <filesystem>

#include "vfx/Metadata.h"
#include "vfx/Templates.h"
#include "vfx/editor/Frames.h"
#include "vfx/editor/Impact.h"
#include "vfx/editor/Picture.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/Image.h"
#include "vfx/editor/Session.h"
#include "vfx/FileIO.h"

using namespace vfx;
using namespace vfx::editor;

namespace {

Effect withImpact(double start, const char* play, double shake, double flash, const char* place = "behind") {
    IdGenerator ids(11);
    const IdSource newId = [&ids]() { return ids.next(); };
    Effect effect = makeEmptyEffect(newId, "Hit", false);
    effect.duration = 2.0;
    effect.loop = "once";
    Layer layer = makeBasicEmitter(newId, "Blast");
    layer.start = start;
    layer.duration = 1.0;
    Module m = makeModule(*Registry::builtin().findModule("impact"), newId());
    *m.find("play") = std::string(play);
    *m.find("shake") = shake;
    *m.find("shakeTime") = 0.4;
    *m.find("flash") = flash;
    *m.find("flashFrames") = std::int64_t{3};
    *m.find("flashPlace") = std::string(place);
    *m.find("flashColor") = Color{1, 0.5, 0, 1};
    layer.modules.push_back(m);
    effect.layers.push_back(layer);
    return effect;
}

}  // namespace

TEST_CASE("an impact fires when its layer starts, shakes and settles", "[impact]") {
    const Effect effect = withImpact(0.5, "start", 0.2, 0.0);
    CHECK(hasImpact(effect));
    const auto events = impactEvents(effect);
    REQUIRE(events.size() == 1);
    CHECK(events[0].time == Catch::Approx(0.5));
    // Nothing before, something during, nothing after.
    CHECK_FALSE(cameraKickAt(effect, events, 0.49).any());
    float biggest = 0;
    for (double t = 0.5; t < 0.9; t += 0.005) {
        const CameraKick k = cameraKickAt(effect, events, t);
        biggest = std::max(biggest, std::hypot(k.x, k.y));
        CHECK(std::abs(k.x) <= 0.2f + 1e-5f);
        CHECK(std::abs(k.roll) <= 1.0f + 1e-5f);
    }
    CHECK(biggest > 0.05f);
    CHECK_FALSE(cameraKickAt(effect, events, 0.91).any());
    // It dies away: the second half is gentler than the first.
    float early = 0, late = 0;
    for (double t = 0.5; t < 0.7; t += 0.002) early = std::max(early, std::abs(cameraKickAt(effect, events, t).x));
    for (double t = 0.7; t < 0.9; t += 0.002) late = std::max(late, std::abs(cameraKickAt(effect, events, t).x));
    CHECK(late < early * 0.5f);
    // The same effect shakes the same way every time.
    CHECK(cameraKickAt(effect, impactEvents(effect), 0.6).x == cameraKickAt(effect, events, 0.6).x);
}

TEST_CASE("an impact flash lasts whole frames, strongest on the first", "[impact]") {
    Effect effect = withImpact(0.0, "start", 0.0, 0.9);
    effect.frameRate = 30.0;
    const auto events = impactEvents(effect);
    const CameraKick first = cameraKickAt(effect, events, 0.01);
    CHECK(first.flash.a == Catch::Approx(0.9));
    CHECK(first.flash.g == Catch::Approx(0.5));
    CHECK(first.flashBehind);
    CHECK(cameraKickAt(effect, events, 1.0 / 30.0 + 0.001).flash.a == Catch::Approx(0.6));
    CHECK(cameraKickAt(effect, events, 2.0 / 30.0 + 0.001).flash.a == Catch::Approx(0.3));
    CHECK(cameraKickAt(effect, events, 3.0 / 30.0 + 0.001).flash.a == 0.0);
}

TEST_CASE("an impact can fire at every burst, and a loop repeats it", "[impact]") {
    Effect effect = withImpact(0.0, "bursts", 0.1, 0.0);
    for (Module& m : effect.layers[0].modules) {
        if (m.type == "emission") {
            *m.find("rate") = 0.0;
            *m.find("bursts") = BurstList{{Burst{0.2, 10}, Burst{0.6, 10}}};
        }
    }
    const auto events = impactEvents(effect);
    REQUIRE(events.size() == 2);
    CHECK(events[0].time == Catch::Approx(0.2));
    CHECK(events[1].time == Catch::Approx(0.6));
    effect.loop = "loop";
    // The second pass shakes like the first.
    CHECK(cameraKickAt(effect, events, 2.25).x == Catch::Approx(cameraKickAt(effect, events, 0.25).x));
}

TEST_CASE("a camera kick moves a picture and flashes behind or over it", "[impact]") {
    Picture p;
    p.width = 20;
    p.height = 10;
    p.rgba.assign(20 * 10 * 4, 0);
    // One opaque red dot at (5, 5).
    auto px = [&](int x, int y) { return &p.rgba[(static_cast<std::size_t>(y) * 20 + static_cast<std::size_t>(x)) * 4]; };
    px(5, 5)[0] = 255;
    px(5, 5)[3] = 255;
    CameraKick move;
    move.x = 3.0f;  // 3 units at 1 pixel a unit
    Picture moved = p;
    applyCameraKick(moved, move, 1.0f, true);
    CHECK(px(5, 5)[3] == 255);
    CHECK(moved.pixel(8, 5)[3] == 255);
    CHECK(moved.pixel(5, 5)[3] == 0);

    CameraKick behind;
    behind.flash = Color{1, 1, 1, 0.5};
    behind.flashBehind = true;
    Picture b = p;
    applyCameraKick(b, behind, 1.0f, true);
    CHECK(b.pixel(5, 5)[0] == 255);  // the dot stays red on top
    CHECK(b.pixel(5, 5)[1] == 0);
    CHECK(b.pixel(0, 0)[3] == 128);  // the empty background flashes
    CHECK(b.pixel(0, 0)[0] == 255);

    CameraKick over = behind;
    over.flashBehind = false;
    Picture o = p;
    applyCameraKick(o, over, 1.0f, true);
    CHECK(o.pixel(5, 5)[1] > 100);  // washed toward white
}

Image loadPng(const std::filesystem::path& path) {
    auto bytes = readFile(path);
    REQUIRE(bytes);
    auto image = decodePng(bytes.value());
    REQUIRE(image);
    return image.value();
}

const std::uint8_t* pixelOf(const Image& image, int x, int y) {
    return &image.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(x)) * 4u];
}

TEST_CASE("exported frames carry the camera impacts only when asked", "[impact][frames]") {
    Effect effect = withImpact(0.0, "start", 0.0, 1.0, "behind");
    effect.duration = 0.2;
    const auto folder = std::filesystem::temp_directory_path() / "vfxforge-impact-frames";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    FrameOptions options;
    options.width = 32;
    options.height = 32;
    options.sheet = false;
    options.cameraImpacts = true;
    auto written = exportFrames(effect, options, folder, "flash");
    REQUIRE(written);
    const Image first = loadPng(written.value().folder / "flash_0000.png");
    CHECK(pixelOf(first, 0, 0)[3] == 255);  // the first frame is the flash
    // Orange kept in linear light (green 0.5) shows as screen colour.
    CHECK(pixelOf(first, 0, 0)[1] == static_cast<int>(std::lround(linearToSrgb(0.5) * 255.0)));
    const Image later = loadPng(written.value().folder / "flash_0005.png");
    CHECK(pixelOf(later, 0, 0)[3] == 0);
    options.cameraImpacts = false;
    auto plain = exportFrames(effect, options, folder, "plain");
    REQUIRE(plain);
    CHECK(pixelOf(loadPng(plain.value().folder / "plain_0000.png"), 0, 0)[3] == 0);
    std::filesystem::remove_all(folder);
}

TEST_CASE("the library's big hits shake the camera", "[impact][presets]") {
    for (const char* id : {"toon-hit", "toon-explosion", "fire-blast", "hit-impact", "candy-bomb", "area-blast",
                           "colour-bomb", "lightning-strike", "ground-slam", "wind-up-blast", "ground-slam-3d",
                           "explosion-3d", "lightning-strike-3d", "meteor-strike-3d", "impact-frames-3d",
                           "combo-amazing", "crate-break"}) {
        INFO(id);
        IdGenerator ids(5);
        const IdSource newId = [&ids]() { return ids.next(); };
        auto effect = makePreset(id, newId);
        REQUIRE(effect);
        const auto events = impactEvents(effect.value());
        REQUIRE(events.size() >= 1);
        // The hit lands while the effect plays, and something happens then.
        CHECK(events[0].time >= 0.0);
        CHECK(events[0].time < effect.value().duration);
        CHECK(cameraKickAt(effect.value(), events, events[0].time + 0.01).any());
    }
    // A quiet effect stays quiet.
    IdGenerator ids(5);
    const IdSource newId = [&ids]() { return ids.next(); };
    CHECK_FALSE(hasImpact(makePreset("soft-glow", newId).value()));
}

TEST_CASE("toon explosion flashes behind at its first frame", "[impact][presets][selftest]") {
    IdGenerator ids(5);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("toon-explosion", newId).value();
    const auto events = impactEvents(effect);
    REQUIRE(!events.empty());
    for (double t : {0.0, 0.01, 0.03, 0.05, 0.08}) {
        const CameraKick k = cameraKickAt(effect, events, t);
        INFO("t " << t << " event " << events[0].time << " flash " << k.flash.a << " behind " << k.flashBehind);
        CHECK(true);
        if (t == 0.01) {
            CHECK(k.flash.a > 0.5f);
            CHECK(k.flashBehind);
        }
    }
}

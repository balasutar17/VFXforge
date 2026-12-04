#include <catch2/catch_amalgamated.hpp>

#include <cmath>

#include "vfx/Id.h"
#include "vfx/Program.h"
#include "vfx/Simulation.h"
#include "vfx/editor/Fluid.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/UnityExport.h"

using namespace vfx;
using namespace vfx::editor;

namespace {

SpriteMesh::FluidLook look() {
    SpriteMesh::FluidLook l;
    l.on = true;
    l.erode = 0.5f;
    l.holes = 0.0f;
    l.rim = 0.0f;
    l.wobble = 0.0f;
    const float core[3] = {1.0f, 1.0f, 0.6f}, body[3] = {1.0f, 0.4f, 0.0f}, smoke[3] = {0.1f, 0.05f, 0.05f},
                rim[3] = {1.0f, 0.7f, 0.2f};
    for (int c = 0; c < 3; ++c) {
        l.core[c] = core[c];
        l.body[c] = body[c];
        l.smoke[c] = smoke[c];
        l.rimColor[c] = rim[c];
    }
    l.centreX = 0.0f;
    l.centreY = 0.0f;
    l.unit = 50.0f;
    return l;
}

struct Frame {
    RenderFrame frame;
    View view;
};

Frame archBlastAt(double t) {
    static IdGenerator ids(5);
    const IdSource newId = [&]() { return ids.next(); };
    const Effect effect = makePreset("arch-blast", newId).value();
    Simulation simulation(compileEffect(effect));
    simulation.seek(static_cast<std::int64_t>(t / kSimulationStep + 0.5));
    Frame f;
    simulation.extract(f.frame);
    const PresetInfo* info = findPreset("arch-blast");
    f.view.width = 200.0f;
    f.view.height = 200.0f;
    f.view.centerX = info->viewX;
    f.view.centerY = info->viewY;
    f.view.unitsHigh = info->viewHeight;
    return f;
}

Picture blank(int w, int h) {
    Picture p;
    p.width = w;
    p.height = h;
    p.rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
    return p;
}

}  // namespace

TEST_CASE("fluid noise is smooth, in range and the same every time", "[fluid]") {
    float lowest = 1.0f, highest = 0.0f;
    for (int i = 0; i < 400; ++i) {
        const float x = -7.0f + 0.037f * static_cast<float>(i), y = 3.0f - 0.021f * static_cast<float>(i);
        const float n = fluidNoise(x, y);
        lowest = std::min(lowest, n);
        highest = std::max(highest, n);
        CHECK(std::fabs(fluidNoise(x + 0.001f, y) - n) < 0.01f);
        CHECK(fluidNoise(x, y) == n);
    }
    CHECK(lowest >= 0.0f);
    CHECK(highest <= 1.0f);
    CHECK(highest - lowest > 0.4f);
}

TEST_CASE("a fluid pixel is a flat band picked by heat", "[fluid]") {
    const auto l = look();
    float out[4];
    // Too little fluid: nothing.
    fluidPixel(0.1f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, l, out);
    CHECK(out[3] == 0.0f);
    // Thick and hot in the middle: the core colour, solid.
    fluidPixel(3.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, l, out);
    CHECK(out[3] == Catch::Approx(1.0f));
    CHECK(out[2] == Catch::Approx(l.core[2]));
    // Thick and warm: the body.
    fluidPixel(3.0f, 3.0f * 0.55f, 0.0f, 0.0f, 0.0f, 0.0f, l, out);
    CHECK(out[1] == Catch::Approx(l.body[1]));
    // Thick and cold: smoke.
    fluidPixel(3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, l, out);
    CHECK(out[0] == Catch::Approx(l.smoke[0]));
}

TEST_CASE("cooled fluid wears away where hot fluid stays", "[fluid]") {
    const auto l = look();
    float hot[4], cold[4];
    // Just past the threshold, near the middle of the blast.
    fluidPixel(0.8f, 0.8f, 0.0f, 0.0f, 10.0f, 0.0f, l, hot);
    fluidPixel(0.8f, 0.0f, 0.0f, 0.0f, 10.0f, 0.0f, l, cold);
    CHECK(hot[3] > 0.9f);
    CHECK(cold[3] == 0.0f);
}

TEST_CASE("the rim lights the edges that face the blast", "[fluid]") {
    auto l = look();
    l.rim = 1.0f;
    float facing[4], away[4];
    // A pixel to the right of the middle, at an edge of warm fluid. Density
    // rising to the right means its outside is toward the middle: rim.
    fluidPixel(0.6f, 0.6f * 0.55f, 0.05f, 0.0f, 100.0f, 0.0f, l, facing);
    // Density rising toward the middle: an outer edge, no rim.
    fluidPixel(0.6f, 0.6f * 0.55f, -0.05f, 0.0f, 100.0f, 0.0f, l, away);
    REQUIRE(facing[3] > 0.0f);
    REQUIRE(away[3] > 0.0f);
    CHECK(facing[1] / facing[3] == Catch::Approx(l.rimColor[1]));
    CHECK(away[1] / away[3] != Catch::Approx(l.rimColor[1]));
}

TEST_CASE("a fluid layer draws only in the field pass, as one shape", "[fluid]") {
    Frame f = archBlastAt(0.2);
    REQUIRE(hasFluid(f.frame));
    SpriteMesh colour, field;
    buildSpriteMesh(f.frame, f.view, colour);
    buildSpriteMesh(f.frame, f.view, field, nullptr, SpritePass::FluidField);
    // The flash, streaks and embers are ordinary particles; the fire is fluid.
    CHECK(field.drawn > 0);
    std::size_t fluid = 0, other = 0;
    for (const RenderBatch& b : f.frame.batches) {
        (b.fluid ? fluid : other) += b.count;
    }
    CHECK(fluid > 0);
    CHECK(field.drawn <= fluid);
    CHECK(colour.drawn <= other);
    REQUIRE(field.fluid.on);
    CHECK(field.fluid.unit > 1.0f);
    CHECK(field.fluid.centreX > 0.0f);
    CHECK(field.fluid.centreX < 200.0f);

    Picture picture = blank(200, 200);
    composeFluid(picture, drawFluidField(field, 200, 200), field.fluid);
    int covered = 0;
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 200; ++x) {
            covered += picture.pixel(x, y)[3] > 200 ? 1 : 0;
        }
    }
    CHECK(covered > 2000);
}

TEST_CASE("the explosion cools from core to smoke", "[fluid]") {
    const auto bandShare = [](double t, int band) {
        Frame f = archBlastAt(t);
        SpriteMesh field;
        buildSpriteMesh(f.frame, f.view, field, nullptr, SpritePass::FluidField);
        Picture picture = blank(200, 200);
        composeFluid(picture, drawFluidField(field, 200, 200), field.fluid);
        const float* target = band == 0 ? field.fluid.core : band == 1 ? field.fluid.body : field.fluid.smoke;
        int n = 0, all = 0;
        for (int y = 0; y < 200; ++y) {
            for (int x = 0; x < 200; ++x) {
                const std::uint8_t* p = picture.pixel(x, y);
                if (p[3] < 250) {
                    continue;
                }
                ++all;
                const bool same = std::abs(p[0] - std::lround(target[0] * 255.0f)) < 6 &&
                                  std::abs(p[1] - std::lround(target[1] * 255.0f)) < 6 &&
                                  std::abs(p[2] - std::lround(target[2] * 255.0f)) < 6;
                n += same ? 1 : 0;
            }
        }
        return all > 0 ? static_cast<double>(n) / all : 0.0;
    };
    CHECK(bandShare(0.12, 0) > 0.5);  // early: mostly core
    CHECK(bandShare(0.3, 1) > 0.3);   // then the fire
    CHECK(bandShare(0.75, 2) > 0.5);  // then smoke
}

TEST_CASE("Unity export says toon fluid needs frames", "[fluid]") {
    static IdGenerator ids(3);
    const IdSource newId = [&]() { return ids.next(); };
    const auto notes = unityBlendNotes(makePreset("arch-blast", newId).value());
    bool said = false;
    for (const auto& n : notes) {
        said = said || n.find("toon fluid") != std::string::npos;
    }
    CHECK(said);
}

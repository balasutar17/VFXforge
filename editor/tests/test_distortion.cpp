// Distortion layers: drawn only into the mask, never as colour, and the
// picture bent by the mask where it is and nowhere else.
#include <catch2/catch_amalgamated.hpp>

#include <cmath>
#include <cstdlib>

#include "vfx/Program.h"
#include "vfx/Simulation.h"
#include "vfx/Templates.h"
#include "vfx/editor/Distortion.h"
#include "vfx/editor/Picture.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/SpriteMesh.h"
#include "vfx/editor/UnityExport.h"
#include "vfx/editor/UnityFiles.h"

#include <nlohmann/json.hpp>

using namespace vfx;
using namespace vfx::editor;

namespace {

Picture checker(int w, int h) {
    Picture p;
    p.width = w;
    p.height = h;
    p.rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint8_t* q = &p.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u];
            const bool light = ((x / 12) + (y / 12)) % 2 == 0;
            q[0] = q[1] = q[2] = light ? 200 : 60;
            q[3] = 255;
        }
    }
    return p;
}

int changed(const Picture& a, const Picture& b, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            n += std::abs(a.pixel(x, y)[0] - b.pixel(x, y)[0]) > 20 ? 1 : 0;
        }
    }
    return n;
}

}  // namespace

TEST_CASE("distortion layers draw only into the mask", "[distortion]") {
    IdGenerator ids(3);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("fire-blast", newId).value();
    Simulation sim(compileEffect(effect));
    sim.seek(static_cast<std::int64_t>(0.15 / kSimulationStep));
    RenderFrame frame;
    sim.extract(frame);
    REQUIRE(hasDistortion(frame));
    View view;
    view.width = 320;
    view.height = 240;
    view.centerY = 0;
    view.unitsHigh = 8;
    SpriteMesh colour, mask;
    buildSpriteMesh(frame, view, colour, nullptr, SpritePass::Colour);
    buildSpriteMesh(frame, view, mask, nullptr, SpritePass::DistortionMask);
    CHECK(mask.drawn > 0);
    // Every corner of the mask is red or green and nothing else, added up.
    for (const SpriteVertex& v : mask.vertices) {
        REQUIRE(v.b == 0.0f);
        REQUIRE(v.a == 0.0f);
    }
    for (const SpriteRun& run : mask.runs) {
        CHECK(run.blend == BlendMode::Additive);
    }
    // And the colour pass has none of the distortion layers' particles.
    RenderFrame without = frame;
    for (RenderBatch& b : without.batches) {
        if (b.distortion > 0.0f) {
            b.count = 0;
        }
    }
    SpriteMesh plain;
    buildSpriteMesh(without, view, plain, nullptr, SpritePass::Colour);
    CHECK(plain.drawn == colour.drawn);
}

TEST_CASE("the picture bends where the mask is and nowhere else", "[distortion]") {
    IdGenerator ids(3);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("fire-blast", newId).value();
    Simulation sim(compileEffect(effect));
    sim.seek(static_cast<std::int64_t>(0.15 / kSimulationStep));
    RenderFrame frame;
    sim.extract(frame);
    View view;
    view.width = 320;
    view.height = 240;
    view.centerY = 0;
    view.unitsHigh = 8;
    SpriteMesh mask;
    buildSpriteMesh(frame, view, mask, nullptr, SpritePass::DistortionMask);
    const Picture maskPicture = drawPicture(mask, 320, 240, ScreenColor{0, 0, 0});
    const Picture before = checker(320, 240);
    Picture after = before;
    applyDistortion(after, maskPicture, 0.15);
    // The middle, where the haze and the ring are, is bent; the corners are not.
    CHECK(changed(before, after, 100, 60, 220, 180) > 300);
    CHECK(changed(before, after, 0, 0, 30, 30) == 0);
    CHECK(changed(before, after, 290, 210, 320, 240) == 0);
    // With no mask nothing changes.
    Picture none = before;
    Picture empty = maskPicture;
    std::fill(empty.rgba.begin(), empty.rgba.end(), std::uint8_t{0});
    applyDistortion(none, empty, 0.15);
    CHECK(changed(before, none, 0, 0, 320, 240) == 0);
    if (const char* out = std::getenv("VFX_DISTORTION_OUT")) {
        (void)writePng(std::string(out) + "/before.png", before);
        (void)writePng(std::string(out) + "/after.png", after);
        (void)writePng(std::string(out) + "/mask.png", maskPicture);
    }
}

TEST_CASE("the haze ripples move with time", "[distortion]") {
    float ax, ay, bx, by;
    hazeOffset(0.3f, 0.4f, 0.0f, ax, ay);
    hazeOffset(0.3f, 0.4f, 0.1f, bx, by);
    CHECK(std::abs(ax - bx) + std::abs(ay - by) > 0.05f);
    CHECK(std::abs(ax) <= 1.0f);
    CHECK(std::abs(ay) <= 1.0f);
}

TEST_CASE("distortion layers reach Unity for the distortion shader", "[distortion][unity]") {
    IdGenerator ids(3);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("fire-blast", newId).value();
    const auto root = nlohmann::json::parse(unityDescription(effect));
    bool haze = false, lens = false;
    for (const auto& layer : root["layers"]) {
        if (!layer["render"].contains("distortion")) {
            continue;
        }
        const auto& d = layer["render"]["distortion"];
        CHECK(d["strength"].get<double>() > 0.0);
        (d["lens"].get<bool>() ? lens : haze) = true;
    }
    CHECK(haze);
    CHECK(lens);
    bool shader = false, used = false;
    for (const UnityFile& f : unityHelperSources()) {
        shader = shader || (f.path == "Shaders/VFXForgeDistortion.shader" && f.text.find("_CameraOpaqueTexture") != std::string::npos &&
                            f.text.find("GrabPass") != std::string::npos);
        used = used || (f.path == "Editor/VFXForgeImporter.cs" && f.text.find("VFXForgeDistortion.shader") != std::string::npos);
    }
    CHECK(shader);
    CHECK(used);
}

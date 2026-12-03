#include <catch2/catch_amalgamated.hpp>

#include <nlohmann/json.hpp>

#include "vfx/Id.h"
#include "vfx/Simulation.h"
#include "vfx/editor/Frames.h"
#include "vfx/editor/Lighting.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/UnityExport.h"
#include "vfx/editor/UnityFiles.h"

using namespace vfx;
using namespace vfx::editor;

TEST_CASE("lit smoke is bright toward the light and dark away from it", "[lighting]") {
    LightSetting light;
    light.strength = 1.0f;
    light.angle = 3.14159265f / 2.0f;  // from above
    const auto shade = [&](float bx, float by) {
        float r = 0.5f, g = 0.5f, b = 0.5f;
        applyLight(r, g, b, 0.8f, 0.0f, 0.0f, bx, by, light);
        return r;
    };
    CHECK(shade(0.0f, 0.8f) > shade(0.0f, 0.0f));
    CHECK(shade(0.0f, 0.0f) > shade(0.0f, -0.8f));
    CHECK(shade(0.0f, -0.95f) >= 0.5f * light.shadow - 1e-3f);
    // Nothing changes at strength 0.
    light.strength = 0.0f;
    CHECK(shade(0.0f, 0.8f) == 0.5f);

    // The under light warms only what faces down.
    light.strength = 1.0f;
    light.under = 1.0f;
    float r1 = 0.5f, g1 = 0.5f, b1 = 0.5f, r2 = 0.5f, g2 = 0.5f, b2 = 0.5f;
    applyLight(r1, g1, b1, 0.8f, 0, 0, 0.0f, -0.8f, light);
    applyLight(r2, g2, b2, 0.8f, 0, 0, 0.0f, 0.8f, light);
    CHECK(r1 - b1 > r2 - b2);
}

TEST_CASE("the lit smoke plume is drawn lit, brighter at the top-left than flat", "[lighting][frames]") {
    IdGenerator ids(4);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("lit-smoke-plume", newId).value();
    Simulation sim(compileEffect(effect));
    sim.seek(150);
    RenderFrame frame;
    sim.extract(frame);
    bool lit = false;
    for (const RenderBatch& b : frame.batches) {
        lit = lit || b.lighting > 0.0f;
    }
    CHECK(lit);

    // The library's own smoke is lit, toon smoke is not.
    const auto litLayers = [&](const char* id) {
        int n = 0;
        const Effect made = makePreset(id, newId).value();
        for (const Layer& layer : made.layers) {
            for (const Module& m : layer.modules) {
                if (m.type == "sprite" && std::get<double>(*m.find("lighting")) > 0.0) {
                    ++n;
                }
            }
        }
        return n;
    };
    CHECK(litLayers("explosion-3d") >= 1);
    CHECK(litLayers("toon-explosion") == 0);

    // Unity gets the light for its particle shader.
    const auto root = nlohmann::json::parse(unityDescription(effect));
    bool exported = false;
    for (const auto& layer : root["layers"]) {
        exported = exported || (layer["render"].contains("lit") && layer["render"]["lit"]["under"].get<double>() > 0.0);
    }
    CHECK(exported);
    bool shader = false, importer = false;
    for (const UnityFile& f : unityHelperSources()) {
        shader = shader || (f.path == "Shaders/VFXForgeParticle.shader" && f.text.find("vfLight(") != std::string::npos);
        importer = importer || (f.path == "Editor/VFXForgeImporter.cs" && f.text.find("\"_Lighting\"") != std::string::npos);
    }
    CHECK(shader);
    CHECK(importer);
}

#include "vfx/editor/Tonemap.h"

TEST_CASE("light past full burns to white, and nothing within full changes", "[tonemap]") {
    float r = 0.9f, g = 0.4f, b = 0.1f;
    burnToWhite(r, g, b);
    CHECK(r == 0.9f);
    CHECK(g == 0.4f);
    CHECK(b == 0.1f);
    float r1 = 1.0f, g1 = 0.0f, b1 = 0.0f;
    burnToWhite(r1, g1, b1);
    CHECK(r1 == 1.0f);
    CHECK(g1 == 0.0f);
    // Stacked orange past full: still at most full, and whiter the further past.
    float r2 = 1.5f, g2 = 0.75f, b2 = 0.15f, r3 = 4.0f, g3 = 2.0f, b3 = 0.4f;
    burnToWhite(r2, g2, b2);
    burnToWhite(r3, g3, b3);
    CHECK(r2 == Catch::Approx(1.0f));
    CHECK(b2 > 0.1f);
    CHECK(b3 > b2);
    CHECK(g3 > g2);
    CHECK(std::max({r3, g3, b3}) <= 1.0f + 1e-6f);
}

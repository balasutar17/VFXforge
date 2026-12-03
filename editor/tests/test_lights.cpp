#include <catch2/catch_amalgamated.hpp>

#include <nlohmann/json.hpp>

#include "vfx/Id.h"
#include "vfx/editor/Lights.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/UnityExport.h"
#include "vfx/editor/UnityFiles.h"

using namespace vfx;
using namespace vfx::editor;

namespace {

Effect preset(const char* id) {
    static IdGenerator ids(9);
    const IdSource newId = [&]() { return ids.next(); };
    return makePreset(id, newId).value();
}

float strongest(const Effect& e, double t) {
    float most = 0.0f;
    for (const LightNow& l : lightsAt(e, lightSources(e), t)) {
        most = std::max(most, l.strength);
    }
    return most;
}

}  // namespace

TEST_CASE("a flash comes up at once and fades away", "[lights]") {
    CHECK(flashEnvelope(-0.1, 0.4f) == 0.0f);
    CHECK(flashEnvelope(0.03, 0.4f) == Catch::Approx(1.0f));
    CHECK(flashEnvelope(0.2, 0.4f) < 1.0f);
    CHECK(flashEnvelope(0.5, 0.4f) == 0.0f);
    CHECK(lightFalloff(0.0f, 4.0f) == 1.0f);
    CHECK(lightFalloff(2.0f, 4.0f) == Catch::Approx(0.5625f));
    CHECK(lightFalloff(4.0f, 4.0f) == 0.0f);
}

TEST_CASE("the library's explosions flash and its fires burn steady", "[lights]") {
    const Effect blast = preset("fire-blast");
    REQUIRE(hasLights(blast));
    const auto sources = lightSources(blast);
    REQUIRE(sources.size() == 1);
    REQUIRE_FALSE(sources[0].flashes.empty());
    const double at = sources[0].flashes[0];
    CHECK(strongest(blast, at + 0.03) > 3.0f);
    CHECK(strongest(blast, at + 0.3) < strongest(blast, at + 0.05));
    CHECK(strongest(blast, at + 1.5) == 0.0f);

    const Effect fire = preset("campfire");
    REQUIRE(hasLights(fire));
    float low = 1e9f, high = 0.0f;
    for (int i = 0; i < 40; ++i) {
        const float s = strongest(fire, 0.5 + i * 0.025);
        low = std::min(low, s);
        high = std::max(high, s);
    }
    CHECK(low > 0.5f);
    CHECK(high - low > 0.1f);  // it flickers
}

TEST_CASE("a light follows its emitter's keyframed movement", "[lights]") {
    const Effect comet = preset("fly-by-comet");
    const auto sources = lightSources(comet);
    REQUIRE(sources.size() == 1);
    const auto early = lightsAt(comet, sources, 0.3);
    const auto late = lightsAt(comet, sources, 1.3);
    REQUIRE(early.size() == 1);
    REQUIRE(late.size() == 1);
    CHECK(late[0].x - early[0].x > 3.0f);
    CHECK(early[0].z == Catch::Approx(0.5f));  // in front of the emitter, toward the camera
}

TEST_CASE("an effect light reaches Unity as a point light", "[lights][unity]") {
    const auto root = nlohmann::json::parse(unityDescription(preset("fire-blast")));
    int lights = 0;
    for (const auto& layer : root["layers"]) {
        if (layer.contains("light")) {
            ++lights;
            CHECK_FALSE(layer["light"]["steady"].get<bool>());
            CHECK(layer["light"]["flashes"].size() >= 1);
            CHECK(layer["light"]["radius"].get<double>() == Catch::Approx(5.0));
        }
    }
    CHECK(lights == 1);
    bool script = false, used = false;
    for (const UnityFile& f : unityHelperSources()) {
        script = script || (f.path == "Runtime/VFXForgeLight.cs" && f.text.find("LightType.Point") != std::string::npos);
        used = used || (f.path == "Editor/VFXForgeImporter.cs" && f.text.find("AddComponent<VFXForge.VFXForgeLight>") != std::string::npos);
    }
    CHECK(script);
    CHECK(used);
}

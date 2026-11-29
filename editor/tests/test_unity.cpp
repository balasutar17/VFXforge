// Exporting to Unity: the translation into Particle System terms, and the
// files that go into a Unity project.
#include <catch2/catch_amalgamated.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "vfx/FileIO.h"
#include "vfx/Templates.h"
#include "vfx/editor/Audio.h"
#include "vfx/editor/Impact.h"
#include "vfx/Metadata.h"
#include "vfx/editor/Image.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/Session.h"
#include "vfx/editor/UnityExport.h"
#include "vfx/editor/UnityFiles.h"

using namespace vfx;
using namespace vfx::editor;
using J = nlohmann::json;

namespace {

Effect preset(const char* id) {
    IdGenerator ids(5);
    const IdSource newId = [&ids]() { return ids.next(); };
    auto made = makePreset(id, newId);
    REQUIRE(made.ok());
    return made.value();
}

J describe(const Effect& effect) { return J::parse(unityDescription(effect)); }

const J& layerNamed(const J& root, const std::string& name) {
    for (const J& layer : root["layers"]) {
        if (layer["name"] == name) {
            return layer;
        }
    }
    FAIL("no layer called " << name);
    return root;
}

// One basic emitter, with a few settings changed through the property table.
Effect single(const std::function<void(Layer&)>& change) {
    IdGenerator ids(9);
    const IdSource newId = [&ids]() { return ids.next(); };
    Effect effect = makeEmptyEffect(newId, "Test", false);
    effect.duration = 2.0;
    Layer layer = makeBasicEmitter(newId, "Layer");
    layer.duration = 2.0;
    change(layer);
    effect.layers.push_back(layer);
    return effect;
}

void put(Layer& layer, const char* type, const char* key, Value value) {
    for (Module& m : layer.modules) {
        if (m.type == type) {
            *m.find(key) = std::move(value);
        }
    }
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

TEST_CASE("the Unity files built into the program are the ones in unity/", "[unity]") {
    const auto& files = unityHelperSources();
    std::set<std::string> paths;
    for (const UnityFile& f : files) {
        INFO(f.path);
        paths.insert(f.path);
        std::string disk = readText(std::filesystem::path(VFX_UNITY_DIR) / f.path);
        std::string::size_type at;
        while ((at = disk.find("\r\n")) != std::string::npos) {
            disk.erase(at, 1);
        }
        CHECK(f.text == disk);
    }
    CHECK(paths.count("Editor/VFXForgeImporter.cs") == 1);
    CHECK(paths.count("Editor/VFXForgeJson.cs") == 1);
    CHECK(paths.count("Shaders/VFXForgeParticle.shader") == 1);
    CHECK(paths.count("README.txt") == 1);
}

TEST_CASE("every preset translates into a complete Unity description", "[unity]") {
    for (const PresetInfo& info : presets()) {
        INFO(info.id);
        const Effect effect = preset(info.id.c_str());
        const J root = describe(effect);
        CHECK(root["format"] == "vfxforge.unity");
        CHECK(root["formatVersion"] == kUnityFormatVersion);
        CHECK(root["name"] == effect.name);
        CHECK(root["duration"] == effect.duration);
        CHECK(root["loop"] == true);
        CHECK(root["atlas"]["columns"] == kAtlasColumns);
        REQUIRE(root["layers"].size() == effect.layers.size());
        int order = 0;
        for (const J& layer : root["layers"]) {
            INFO(layer["name"]);
            for (const char* key : {"startLifetime", "startSpeed", "startSize", "startRotation", "startColor",
                                    "rate", "bursts", "shape", "render", "maxParticles", "seed"}) {
                CHECK(layer.contains(key));
            }
            CHECK(layer["render"]["order"] == order++);
            CHECK(layer["render"]["shape"].get<int>() >= 0);
            CHECK(layer["render"]["shape"].get<int>() < kAtlasColumns * kAtlasRows);
            CHECK(layer["render"]["glow"].get<double>() > 0.0);
            // Unity gradients cannot go above 1, or hold more than 8 keys.
            if (!layer["colorOverLife"].is_null()) {
                CHECK(layer["colorOverLife"]["colors"].size() <= 8);
                CHECK(layer["colorOverLife"]["alphas"].size() <= 8);
                for (const J& k : layer["colorOverLife"]["colors"]) {
                    for (int c = 1; c <= 3; ++c) {
                        CHECK(k[c].get<double>() >= 0.0);
                        CHECK(k[c].get<double>() <= 1.0);
                    }
                }
            }
            for (const J& burst : layer["bursts"]) {
                CHECK(burst[0].get<double>() >= 0.0);
                CHECK(burst[0].get<double>() < effect.duration);
            }
            const J& shape = layer["shape"];
            CHECK((shape["type"] == "circle" || shape["type"] == "sphere" || shape["type"] == "cone" ||
                   shape["type"] == "box" || shape["type"] == "path"));
            if (shape["type"] == "path") {
                // The importer builds its mesh from these.
                REQUIRE(shape["points"].is_array());
                CHECK(shape["points"].size() >= 2);
                CHECK((shape["aim"] == "direction" || shape["aim"] == "outward" || shape["aim"] == "along"));
            }
        }
    }
}

TEST_CASE("start values: colours on screen, rotation clockwise in radians", "[unity]") {
    const Effect effect = single([](Layer& l) {
        put(l, "initial", "color", Color{srgbToLinear(0.5), 1.0, 0.0, 0.75});
        put(l, "initial", "rotation", Value(Scalar::random(0.0, 90.0)));
        put(l, "initial", "lifetime", Value(Scalar::random(0.5, 1.5)));
        put(l, "initial", "size", Value(Scalar::constant(0.4)));
    });
    const J layer = describe(effect)["layers"][0];
    CHECK(layer["startColor"][0].get<double>() == Catch::Approx(0.5).margin(1e-5));
    CHECK(layer["startColor"][1] == 1.0);
    CHECK(layer["startColor"][3] == 0.75);
    CHECK(layer["startLifetime"][0] == 0.5);
    CHECK(layer["startLifetime"][1] == 1.5);
    // 0..90 degrees counter-clockwise is 0..-pi/2 clockwise.
    CHECK(layer["startRotation"][0].get<double>() == Catch::Approx(-1.570796).margin(1e-5));
    CHECK(layer["startRotation"][1].get<double>() == 0.0);
    // The template's size over life is a curve, so start size stays as set.
    CHECK(layer["startSize"].get<double>() == Catch::Approx(0.4));
}

TEST_CASE("a fixed size or opacity multiplier moves into the start values", "[unity]") {
    const Effect effect = single([](Layer& l) {
        put(l, "initial", "size", Value(Scalar::constant(0.5)));
        put(l, "overLife", "size", Value(Scalar::random(1.0, 3.0)));
        put(l, "overLife", "opacity", Value(Scalar::constant(0.5)));
        put(l, "initial", "color", Color{1, 1, 1, 0.8});
    });
    const J layer = describe(effect)["layers"][0];
    CHECK(layer["startSize"][0] == 0.5);
    CHECK(layer["startSize"][1] == 1.5);
    CHECK(layer["sizeOverLife"].is_null());
    CHECK(layer["startColor"][3].get<double>() == Catch::Approx(0.4));
}

TEST_CASE("2D spread from a point becomes an exact arc", "[unity][shape]") {
    // Straight up with 30 degrees either side: an arc of 60 starting at 60.
    J shape = describe(single([](Layer& l) { put(l, "initial", "spread", Value(30.0)); }))["layers"][0]["shape"];
    CHECK(shape["type"] == "circle");
    CHECK(shape["arc"].get<double>() == Catch::Approx(60.0));
    CHECK(shape["rotation"][2].get<double>() == Catch::Approx(60.0));
    CHECK(shape["exact"] == true);

    // Every direction.
    shape = describe(single([](Layer& l) { put(l, "initial", "spread", Value(180.0)); }))["layers"][0]["shape"];
    CHECK(shape["type"] == "circle");
    CHECK(shape["arc"] == 360.0);

    // To the right with none: a sliver of arc centred on 0 degrees.
    shape = describe(single([](Layer& l) {
        put(l, "initial", "direction", Value(Vec3{1, 0, 0}));
        put(l, "initial", "spread", Value(0.0));
    }))["layers"][0]["shape"];
    CHECK(shape["arc"].get<double>() < 0.01);
    CHECK(shape["rotation"][2].get<double>() == Catch::Approx(0.0).margin(1e-6));
}

TEST_CASE("a rectangle sending particles up is a box facing up", "[unity][shape]") {
    const J shape = describe(single([](Layer& l) {
                        put(l, "shape", "shape", Value(std::string("rectangle")));
                        put(l, "shape", "size", Value(Vec3{4, 0.5, 1}));
                        put(l, "initial", "spread", Value(18.0));
                    }))["layers"][0]["shape"];
    CHECK(shape["type"] == "box");
    // Unity boxes emit along their own Z: turned -90 degrees about X, Z points
    // up the screen and the rectangle's height runs along it.
    CHECK(shape["rotation"][0].get<double>() == Catch::Approx(-90.0));
    CHECK(shape["rotation"][1].get<double>() == Catch::Approx(0.0));
    CHECK(shape["scale"][0].get<double>() == Catch::Approx(4.0));
    CHECK(shape["scale"][1].get<double>() == Catch::Approx(0.0).margin(1e-6));
    CHECK(shape["scale"][2].get<double>() == Catch::Approx(0.5));
    // 18 degrees each way: the Random Direction measured in Unity to fan a flat
    // box out to 18 degrees (between 14.8 at 0.05 and 23.6 at 0.08).
    CHECK(shape["randomDirection"].get<double>() == Catch::Approx(0.05 + (18.0 - 14.8) / (23.6 - 14.8) * 0.03).epsilon(1e-4));
    CHECK(shape["edge"] == false);
}

TEST_CASE("a frame outline is a flat box emitting from its edges", "[unity][shape]") {
    const J root = describe(preset("frame-sparkle"));
    const J shape = layerNamed(root, "Outline")["shape"];
    CHECK(shape["type"] == "box");
    CHECK(shape["edge"] == true);
    // The box is turned to send particles up, so the outline's height runs
    // along the box's own Z; it is still the same rectangle in the world.
    CHECK(shape["rotation"][0].get<double>() == Catch::Approx(-90.0));
    CHECK(shape["scale"][0].get<double>() == Catch::Approx(5.2));
    CHECK(shape["scale"][1].get<double>() == Catch::Approx(0.0).margin(1e-6));
    CHECK(shape["scale"][2].get<double>() == Catch::Approx(3.2));
}

TEST_CASE("3D points become cones or spheres", "[unity][shape]") {
    auto threeD = [](double spread) {
        IdGenerator ids(3);
        const IdSource newId = [&ids]() { return ids.next(); };
        Effect effect = makeEmptyEffect(newId, "Test", true);
        Layer layer = makeBasicEmitter(newId, "Layer");
        put(layer, "initial", "spread", Value(spread));
        put(layer, "initial", "direction", Value(Vec3{1, 0, 0}));
        effect.layers.push_back(layer);
        return describe(effect)["layers"][0]["shape"];
    };
    J shape = threeD(40);
    CHECK(shape["type"] == "cone");
    CHECK(shape["angle"].get<double>() == Catch::Approx(40.0));
    CHECK(shape["rotation"][1].get<double>() == Catch::Approx(90.0));  // +Z turned to +X
    shape = threeD(180);
    CHECK(shape["type"] == "sphere");
}

TEST_CASE("streaks become stretched billboards", "[unity][render]") {
    const J root = describe(preset("fire-blast"));
    const J sparks = layerNamed(root, "Sparks")["render"];
    CHECK(sparks["mode"] == "stretched");
    // The streak's own 0.045 s of travel, and the motion blur's half frame at 30 fps.
    CHECK(sparks["velocityScale"].get<double>() == Catch::Approx(0.045 + 0.5 / 30.0));
    CHECK(sparks["lengthScale"] == 1.0);
    CHECK(sparks["shapeName"] == "streak");
    CHECK(sparks["additive"] == true);
    const J smoke = layerNamed(root, "Smoke")["render"];
    CHECK(smoke["mode"] == "billboard");
    CHECK(smoke["additive"] == false);
    CHECK(smoke["shapeName"] == "smoke");
}

TEST_CASE("motion blur reaches Unity as streaks on round particles, and nothing else", "[unity][render][motion-blur]") {
    Effect blurred = preset("fire-blast");
    CHECK(describe(blurred)["motionBlur"].get<double>() == Catch::Approx(0.5));
    // A round particle (the soft dot) is drawn as a streak the blur's length.
    Effect dots = single([](Layer&) {});
    dots.frameRate = 24.0;
    const J dot = describe(dots)["layers"][0]["render"];
    CHECK(dot["mode"] == "stretched");
    CHECK(dot["velocityScale"].get<double>() == Catch::Approx(0.5 / 24.0).margin(1e-6));
    CHECK(dot["lengthScale"] == 1.0);
    CHECK(dot["blurOnly"] == true);
    // With no blur it is an ordinary billboard again.
    dots.motionBlur = 0.0;
    CHECK(describe(dots)["layers"][0]["render"]["mode"] == "billboard");
    CHECK(describe(dots)["motionBlur"].get<double>() == 0.0);
    // A shape that would turn with its way of travel stays a billboard.
    Effect stars = single([](Layer& layer) { put(layer, "sprite", "shape", Value(std::string("star"))); });
    CHECK(describe(stars)["layers"][0]["render"]["mode"] == "billboard");
    // Smoke puffs turn, and a streak in Unity cannot: they stay billboards.
    CHECK(layerNamed(describe(blurred), "Smoke")["render"]["mode"] == "billboard");
}

TEST_CASE("a layer lying flat tells Unity how far it leans", "[unity][render]") {
    const J root = describe(preset("magic-circle"));
    const J circle = layerNamed(root, "Circle")["render"];
    CHECK(circle["mode"] == "billboard");
    CHECK(circle["tilt"].get<double>() == Catch::Approx(70.0));
    CHECK(circle["shapeName"] == "sigil");
    // Upright streaks are not laid flat.
    const J beams = layerNamed(root, "Beams")["render"];
    CHECK(beams["mode"] == "stretched");
    CHECK_FALSE(beams.contains("tilt"));
    CHECK(beams["shapeName"] == "beam");
    // And a layer that faces the viewer says nothing about leaning.
    CHECK_FALSE(layerNamed(describe(preset("soft-glow")), "Glow")["render"].contains("tilt"));
    // The importer knows what to do with it.
    std::string importer;
    for (const UnityFile& f : unityHelperSources()) {
        if (f.path == "Editor/VFXForgeImporter.cs") {
            importer = f.text;
        }
    }
    CHECK(importer.find("\"tilt\"") != std::string::npos);
    CHECK(importer.find("startRotation3D") != std::string::npos);
}

TEST_CASE("a white-hot gradient keeps its brightness in the glow", "[unity][render]") {
    const J root = describe(preset("campfire"));
    const J flames = layerNamed(root, "Flames");
    // The hot end of the gradient is 2.6 times the colour, and the layer's
    // glow is 0.7: the gradient is divided by 2.6 and the glow multiplied.
    CHECK(flames["render"]["glow"].get<double>() == Catch::Approx(0.7 * 2.6).epsilon(1e-4));
    const J& first = flames["colorOverLife"]["colors"][0];
    CHECK(first[1].get<double>() == Catch::Approx(1.0));
    CHECK(flames["sizeOverLife"]["keys"].size() == 3);
}

TEST_CASE("a layer that starts late emits only in its own time", "[unity][timing]") {
    // Arcane Burst's outer ring starts 0.06 s into a 2 s effect.
    J root = describe(preset("arcane-burst"));
    const J ring = layerNamed(root, "Outer ring");
    REQUIRE(ring["bursts"].size() == 1);
    CHECK(ring["bursts"][0][0].get<double>() == Catch::Approx(0.06));

    // Level Up's column glow runs for the first 1.2 s of 2.4 at 10 a second.
    root = describe(preset("level-up"));
    const J rate = layerNamed(root, "Column glow")["rate"];
    REQUIRE(rate.is_object());
    const double multiplier = rate["multiplier"];
    CHECK(multiplier == 10.0);
    // Evaluate the straight-line curve at a few moments.
    auto at = [&](double t) {
        const J& keys = rate["keys"];
        for (std::size_t i = 1; i < keys.size(); ++i) {
            const double t0 = keys[i - 1][0], t1 = keys[i][0];
            if (t <= t1) {
                const double v0 = keys[i - 1][1], v1 = keys[i][1];
                return multiplier * (t1 > t0 ? v0 + (v1 - v0) * (t - t0) / (t1 - t0) : v1);
            }
        }
        return multiplier * keys.back()[1].get<double>();
    };
    CHECK(at(0.1) == Catch::Approx(10.0));
    CHECK(at(0.45) == Catch::Approx(10.0));
    CHECK(at(0.6) == Catch::Approx(0.0).margin(1e-6));
    CHECK(at(0.9) == Catch::Approx(0.0).margin(1e-6));
}

TEST_CASE("the shape atlas holds every shape in a grid", "[unity]") {
    const std::string png = unityShapeAtlasPng();
    REQUIRE(png.size() > 1000);
    auto be32 = [&](std::size_t at) {
        return (static_cast<std::uint32_t>(static_cast<std::uint8_t>(png[at])) << 24) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(png[at + 1])) << 16) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(png[at + 2])) << 8) |
               static_cast<std::uint32_t>(static_cast<std::uint8_t>(png[at + 3]));
    };
    CHECK(be32(16) == static_cast<std::uint32_t>(kAtlasColumns * kAtlasTile));
    CHECK(be32(20) == static_cast<std::uint32_t>(kAtlasRows * kAtlasTile));
    CHECK(png[25] == 6);  // red, green, blue and alpha
    CHECK(kAtlasColumns * kAtlasRows >= kSpriteShapeCount);
    CHECK(png.size() < 2'000'000u);  // compressed: mostly empty space
}

TEST_CASE("an export writes the helper, the atlas and the effect", "[unity][files]") {
    Effect effect = preset("toon-hit");
    effect.name = "Toon: Hit / big?";
    CHECK(unityFileStem(effect) == "Toon_ Hit _ big_");
    effect.name = "  Spark  ";
    CHECK(unityFileStem(effect) == "Spark");

    const auto files = unityExportFiles(effect);
    std::set<std::string> paths;
    for (const TarEntry& f : files) {
        CHECK(f.path.rfind("Assets/VFXForge/", 0) == 0);
        paths.insert(f.path);
    }
    CHECK(paths.count("Assets/VFXForge/Editor/VFXForgeImporter.cs") == 1);
    CHECK(paths.count("Assets/VFXForge/Shaders/VFXForgeParticle.shader") == 1);
    CHECK(paths.count("Assets/VFXForge/Textures/VFXForgeShapes.png") == 1);
    CHECK(paths.count("Assets/VFXForge/Effects/Spark.vfxforge") == 1);

    // Into a folder that is not a Unity project: refused, nothing written.
    const auto base = std::filesystem::temp_directory_path() / "vfxforge_unity_test";
    std::filesystem::remove_all(base);
    std::filesystem::create_directories(base);
    const Status refused = exportToUnityProject(effect, base);
    CHECK_FALSE(refused.ok());
    CHECK_FALSE(std::filesystem::exists(base / "Assets"));

    // Into a Unity project.
    std::filesystem::create_directories(base / "Assets");
    std::filesystem::create_directories(base / "ProjectSettings");
    CHECK(isUnityProject(base));
    std::filesystem::path written;
    REQUIRE(exportToUnityProject(effect, base, &written).ok());
    CHECK(written == base / "Assets/VFXForge/Effects/Spark.vfxforge");
    CHECK(readText(written) == unityDescription(effect, {}, unitySounds(effect, {})));
    CHECK(std::filesystem::exists(base / "Assets/VFXForge/Editor/VFXForgeJson.cs"));
    // Each file comes with a .meta holding a GUID that does not change from one
    // export to the next, so the URP renderer's link to the Colours feature holds.
    const auto coloursMeta = base / "Assets/VFXForge/URP/VFXForgeColours.cs.meta";
    const std::string firstMeta = readText(coloursMeta);
    CHECK(firstMeta.rfind("fileFormatVersion: 2\nguid: ", 0) == 0);
    CHECK(firstMeta.size() == std::string("fileFormatVersion: 2\nguid: \n").size() + 32);
    std::filesystem::remove(coloursMeta);
    REQUIRE(exportToUnityProject(effect, base).ok());
    CHECK(readText(coloursMeta) == firstMeta);
    // A .meta Unity already made is left as it is.
    {
        std::ofstream mine(coloursMeta, std::ios::binary | std::ios::trunc);
        mine << "fileFormatVersion: 2\nguid: 0123456789abcdef0123456789abcdef\n";
    }
    // Again, for the same effect: replaced in place, still one file.
    REQUIRE(exportToUnityProject(effect, base).ok());
    CHECK(readText(coloursMeta) == "fileFormatVersion: 2\nguid: 0123456789abcdef0123456789abcdef\n");
    int effects = 0;
    for (const auto& entry : std::filesystem::directory_iterator(base / "Assets/VFXForge/Effects")) {
        effects += entry.path().extension() == ".vfxforge" ? 1 : 0;
    }
    CHECK(effects == 1);
    std::filesystem::remove_all(base);
}

TEST_CASE("a .unitypackage is a gzip of one folder per asset", "[unity][files]") {
    const auto files = unityExportFiles(preset("hearts"));
    const std::string package = makeUnityPackage(files);
    REQUIRE(package.size() > 100);
    CHECK(static_cast<std::uint8_t>(package[0]) == 0x1f);
    CHECK(static_cast<std::uint8_t>(package[1]) == 0x8b);
    // The same files give the same package, byte for byte.
    CHECK(makeUnityPackage(files) == package);
}

TEST_CASE("a layer drawing a sprite sheet exports the picture and its animation",
          "[unity][picture]") {
    const auto folder = std::filesystem::temp_directory_path() / "vfxforge_unity_picture";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "images");
    Image sheet;
    sheet.width = 64;
    sheet.height = 32;
    sheet.rgba.assign(64 * 32 * 4, 200);
    const std::string png = encodePng(sheet);
    REQUIRE(writeFileAtomic(folder / "images" / "fire-00000001.png", png).ok());

    Asset asset;
    asset.id = Id{0xabcdefull};
    asset.path = "images/fire-00000001.png";
    Effect effect = single([&](Layer& layer) {
        put(layer, "sprite", "texture", Value(AssetRef{asset.id}));
        put(layer, "sprite", "columns", Value(std::int64_t{4}));
        put(layer, "sprite", "rows", Value(std::int64_t{2}));
        put(layer, "sprite", "frames", Value(std::int64_t{6}));
        put(layer, "initial", "lifetime", Value(Scalar::constant(1.5)));
    });
    effect.assets.push_back(asset);

    // The picture travels with the effect, before it.
    const auto files = unityExportFiles(effect, folder);
    int pictureAt = -1, effectAt = -1;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (files[i].path == "Assets/VFXForge/Images/fire-00000001.png") {
            pictureAt = static_cast<int>(i);
            CHECK(files[i].bytes == png);
        }
        if (files[i].path == "Assets/VFXForge/Effects/Test.vfxforge") {
            effectAt = static_cast<int>(i);
        }
    }
    REQUIRE(pictureAt >= 0);
    REQUIRE(effectAt > pictureAt);

    // Once over each life: frame over time runs through the six frames used
    // of the eight cells, stopping just short of the seventh.
    const auto pictures = unityPictures(effect, folder);
    REQUIRE(pictures.size() == 1);
    J render = J::parse(unityDescription(effect, pictures))["layers"][0]["render"];
    CHECK(render["picture"] == "Assets/VFXForge/Images/fire-00000001.png");
    J sheetInfo = render["sheet"];
    CHECK(sheetInfo["columns"] == 4);
    CHECK(sheetInfo["rows"] == 2);
    CHECK(sheetInfo["cycles"] == 1);
    CHECK(sheetInfo["startFrame"] == 0.0);
    const J& keys = sheetInfo["frameOverTime"]["keys"];
    const double multiplier = sheetInfo["frameOverTime"]["multiplier"];
    REQUIRE(keys.size() == 2);
    CHECK(keys[0][1].get<double>() * multiplier == Catch::Approx(0.0));
    CHECK(keys[1][1].get<double>() * multiplier == Catch::Approx(5.99 / 8.0));

    // Looping at 8 frames a second over a 1.5 s life: two plays of six frames.
    auto sprite = [&]() -> Module& {
        for (Module& m : effect.layers[0].modules) {
            if (m.type == "sprite") {
                return m;
            }
        }
        FAIL("no sprite");
        return effect.layers[0].modules[0];
    };
    *sprite().find("animate") = Value(std::string("loop"));
    *sprite().find("fps") = Value(8.0);
    *sprite().find("randomStart") = Value(true);
    sheetInfo = J::parse(unityDescription(effect, pictures))["layers"][0]["render"]["sheet"];
    CHECK(sheetInfo["cycles"] == 2);
    CHECK(sheetInfo["startFrame"] == J::array({0.0, 5.99}));

    // One random picture each: no movement, a random start cell.
    *sprite().find("animate") = Value(std::string("random"));
    sheetInfo = J::parse(unityDescription(effect, pictures))["layers"][0]["render"]["sheet"];
    CHECK(sheetInfo["frameOverTime"] == 0.0);
    CHECK(sheetInfo["startFrame"] == J::array({0.0, 5.99}));

    // A picture that can't be found is left out and the layer draws its shape.
    std::filesystem::remove_all(folder);
    CHECK(unityPictures(effect, folder).empty());
    render = J::parse(unityDescription(effect, unityPictures(effect, folder)))["layers"][0]["render"];
    CHECK_FALSE(render.contains("picture"));
    CHECK_FALSE(render.contains("sheet"));
}

TEST_CASE("the importer and shader know about pictures", "[unity][picture]") {
    std::string importer, shader;
    for (const UnityFile& f : unityHelperSources()) {
        if (std::string(f.path) == "Editor/VFXForgeImporter.cs") importer = f.text;
        if (std::string(f.path) == "Shaders/VFXForgeParticle.shader") shader = f.text;
    }
    CHECK(importer.find("textureSheetAnimation") != std::string::npos);
    CHECK(importer.find("\"picture\"") != std::string::npos);
    CHECK(importer.find("Assets/VFXForge/Images/") != std::string::npos);
    CHECK(shader.find("_Picture") != std::string::npos);
}

TEST_CASE("trails become Unity trails, and layer positions carry over", "[unity][trail]") {
    const J sparks = describe(preset("firework-sparks"));
    const J trail = layerNamed(sparks, "Sparks")["render"]["trail"];
    // 0.35 s of a 0.9 to 1.4 s life.
    CHECK(trail["ratio"].get<double>() == Catch::Approx(0.35 / 1.15).margin(1e-4));
    CHECK(trail["width"].get<double>() == Catch::Approx(1.2));
    CHECK_FALSE(layerNamed(sparks, "Flash")["render"].contains("trail"));

    const J comets = describe(preset("stylized-comets"));
    const J& first = comets["layers"][0];
    CHECK(first["shape"]["position"] == J::array({-2.6, 2.4, 0.0}));
    CHECK_FALSE(layerNamed(comets, "Sparkles")["shape"].contains("position"));
}

TEST_CASE("sounds travel to Unity with the moments they play", "[unity][sound]") {
    Effect effect = preset("candy-bomb");  // a hit at the start, a boom at the second blast
    const auto sounds = unitySounds(effect, {});
    REQUIRE(sounds.size() == 2);
    for (const UnityPicture& s : sounds) {
        CHECK(s.path.rfind("Assets/VFXForge/Sounds/lib-", 0) == 0);
        CHECK(decodeWav(s.png).ok());
    }
    const J root = J::parse(unityDescription(effect, {}, sounds));
    const J burst = layerNamed(root, "Burst")["sound"];
    CHECK(burst["clip"] == "Assets/VFXForge/Sounds/lib-hit.wav");
    CHECK(burst["times"] == J::array({0.0}));
    const J puffs = layerNamed(root, "Puffs")["sound"];
    CHECK(puffs["clip"] == "Assets/VFXForge/Sounds/lib-boom.wav");
    CHECK(puffs["times"][0].get<double>() == Catch::Approx(0.35));
    CHECK_FALSE(layerNamed(root, "Candy").contains("sound"));

    // Every file is written, sounds before the effect that uses them.
    const auto files = unityExportFiles(effect);
    std::size_t boom = 0, effectAt = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (files[i].path == "Assets/VFXForge/Sounds/lib-boom.wav") boom = i;
        if (files[i].path.find("/Effects/") != std::string::npos) effectAt = i;
    }
    CHECK(boom > 0);
    CHECK(effectAt > boom);
    bool runtime = false;
    for (const UnityFile& f : unityHelperSources()) {
        runtime = runtime || std::string(f.path) == "Runtime/VFXForgeSound.cs";
    }
    CHECK(runtime);
}

TEST_CASE("turbulence and dissolve are handed to Unity", "[unity][turbulence][dissolve]") {
    Effect effect = preset("soft-glow");
    const auto put = [&](const char* type, const char* key, double value) {
        bool done = false;
        for (Module& m : effect.layers.front().modules) {
            if (m.type == type) {
                if (Value* slot = m.find(key)) {
                    *slot = value;
                    done = true;
                }
            }
        }
        REQUIRE(done);
    };

    // Nothing is said about either until they are used.
    {
        const J layer = describe(effect)["layers"][0];
        CHECK(layer["noise"].is_null());
        CHECK_FALSE(layer["render"].contains("dissolve"));
    }

    put("motion", "turbulence", 1.5);
    put("motion", "turbulenceSize", 2.0);
    put("motion", "turbulenceChange", 0.4);
    put("overLife", "dissolve", 0.6);
    put("overLife", "dissolveSoft", 0.5);
    put("overLife", "dissolveEdge", 0.8);
    const J layer = describe(effect)["layers"][0];

    // Unity's Noise module: its strength is the most it can push, twice the
    // usual push; its frequency is swirls per unit.
    const J& noise = layer["noise"];
    REQUIRE(noise.is_object());
    CHECK(noise["strength"].get<double>() == Catch::Approx(3.0));
    CHECK(noise["frequency"].get<double>() == Catch::Approx(0.5));
    CHECK(noise["scrollSpeed"].get<double>() == Catch::Approx(0.4));
    CHECK(noise["flat"] == true);
    CHECK(noise["exact"] == false);  // Unity's swirls are its own

    const J& dissolve = layer["render"]["dissolve"];
    REQUIRE(dissolve.is_object());
    CHECK(dissolve["share"].get<double>() == Catch::Approx(0.6));
    CHECK(dissolve["soft"].get<double>() == Catch::Approx(0.5));
    CHECK(dissolve["edge"].get<double>() == Catch::Approx(0.8));

    // The importer and the shader both know what to do with them, and the
    // shader's pattern is the preview's pattern.
    std::string importer, shader;
    for (const UnityFile& f : unityHelperSources()) {
        if (f.path == "Editor/VFXForgeImporter.cs") {
            importer = f.text;
        } else if (f.path == "Shaders/VFXForgeParticle.shader") {
            shader = f.text;
        }
    }
    CHECK(importer.find("system.noise") != std::string::npos);
    CHECK(importer.find("\"dissolve\"") != std::string::npos);
    CHECK(importer.find("ParticleSystemVertexStream.AgePercent") != std::string::npos);
    CHECK(importer.find("ParticleSystemVertexStream.StableRandomX") != std::string::npos);
    for (const char* piece : {"_Dissolve", "_DissolveSoft", "_DissolveEdge", "0.1031", "33.33", "0.2033", "0.7556",
                              "seed * 37.0", "seed * 91.0"}) {
        CAPTURE(piece);
        CHECK(shader.find(piece) != std::string::npos);
    }
}

TEST_CASE("a curve with smooth points reaches Unity as the bent curve", "[unity][curves]") {
    Effect effect = preset("soft-glow");
    for (Module& m : effect.layers.front().modules) {
        if (m.type == "overLife") {
            *m.find("size") = Scalar::curve({{0.0, 0.0, true}, {1.0, 1.0, true}});
        }
    }
    const J layer = describe(effect)["layers"][0];
    const J& keys = layer["sizeOverLife"]["keys"];
    // Unity is given the same short straight pieces the preview plays.
    REQUIRE(keys.size() == static_cast<std::size_t>(kCurvePieces) + 1);
    CHECK(keys[0][0].get<double>() == 0.0);
    CHECK(keys[0][1].get<double>() == 0.0);
    CHECK(keys[kCurvePieces][1].get<double>() == Catch::Approx(1.0));
    // Slow at both ends, quick in the middle.
    const double early = keys[1][1].get<double>() - keys[0][1].get<double>();
    const double middle = keys[kCurvePieces / 2 + 1][1].get<double>() - keys[kCurvePieces / 2][1].get<double>();
    CHECK(middle > 4.0 * early);
}

TEST_CASE("3D layers on the ground reach Unity lying down, turning about Y, sorted by distance",
          "[unity][ground]") {
    const J slam = describe(preset("ground-slam-3d"));
    const J crack = layerNamed(slam, "Crack");
    CHECK(crack["render"]["tilt"].get<double>() == Catch::Approx(90.0));
    CHECK(crack["render"]["sort"] == "distance");
    // A circle on the floor sending dust up becomes that ring on the floor,
    // as a mesh whose normals point up: a flat Unity box would have no depth
    // to send its particles along.
    const J dust = layerNamed(slam, "Dust")["shape"];
    CHECK(dust["type"] == "path");
    CHECK(dust["ground"] == true);
    CHECK(dust["closed"] == true);
    CHECK(dust["points"].size() == 64);
    CHECK(dust["points"][0][0].get<double>() == Catch::Approx(1.0));
    CHECK(dust["direction"][1].get<double>() == Catch::Approx(1.0));
    CHECK(dust["aim"] == "direction");
    // Glowing layers need no sorting.
    CHECK_FALSE(layerNamed(slam, "Shockwave")["render"].contains("sort"));

    const J orbs = describe(preset("guardian-orbs-3d"));
    const J orbit = layerNamed(orbs, "Orbs")["orbit"];
    REQUIRE(orbit.is_object());
    CHECK(orbit.contains("y"));
    CHECK_FALSE(orbit.contains("z"));
    // Counter-clockwise from above in VFX Forge; Unity, with Z mirrored so
    // that the effect faces the same way, counts that turn as negative.
    CHECK(orbit["y"].get<double>() < 0.0);
    CHECK(orbit["center"][1].get<double>() == Catch::Approx(1.6));

    std::string importer;
    for (const UnityFile& f : unityHelperSources()) {
        if (std::string(f.path) == "Editor/VFXForgeImporter.cs") importer = f.text;
    }
    CHECK(importer.find("orbitalY") != std::string::npos);
    CHECK(importer.find("\"distance\"") != std::string::npos);
}

TEST_CASE("the 3D model travels with the effect, placed and mirrored for Unity", "[unity][model]") {
    const Model dummy = practiceDummy();
    UnityModel carried;
    carried.model = &dummy;
    carried.place.x = 2.0f;
    carried.place.z = 1.0f;
    carried.place.height = 3.0f;

    const std::string bytes = unityModelBytes(carried);
    REQUIRE(bytes.size() > 16);
    CHECK(bytes.substr(0, 4) == "VFXM");
    const auto u32 = [&](std::size_t at) {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at])) |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 1])) << 8 |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 2])) << 16 |
               static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + 3])) << 24;
    };
    const std::size_t corners = u32(8), indices = u32(12);
    CHECK(corners == dummy.corners());
    CHECK(indices == dummy.triangles.size());
    const std::size_t colourBytes = (corners * 3 + 3) / 4 * 4;
    CHECK(bytes.size() == 16 + corners * 24 + colourBytes + indices * 4);

    // Feet at y 0 and 3 tall, as placed.
    float lowest = 1e9f, highest = -1e9f;
    for (std::size_t i = 0; i < corners; ++i) {
        std::uint32_t bits = u32(16 + i * 12 + 4);
        float y;
        std::memcpy(&y, &bits, 4);
        lowest = std::min(lowest, y);
        highest = std::max(highest, y);
    }
    CHECK(lowest == Catch::Approx(0.0f).margin(1e-4));
    CHECK(highest == Catch::Approx(3.0f).margin(1e-3));

    // Nothing to send without a model, or with one that is too big.
    CHECK(unityModelBytes(UnityModel{}).empty());

    // Only asked-for models are in the files, and the effect names the file.
    const Effect effect = preset("guardian-orbs-3d");
    auto has = [](const std::vector<TarEntry>& files, const std::string& path) {
        for (const TarEntry& f : files) if (f.path == path) return true;
        return false;
    };
    CHECK_FALSE(has(unityExportFiles(effect), unityModelPath(effect)));
    const auto with = unityExportFiles(effect, {}, &carried);
    CHECK(has(with, unityModelPath(effect)));
    CHECK(has(with, "Assets/VFXForge/Shaders/VFXForgeModel.shader"));
    const J described = J::parse(unityDescription(effect, {}, {}, unityModelPath(effect)));
    CHECK(described["model"]["file"] == unityModelPath(effect));
    CHECK_FALSE(J::parse(unityDescription(effect)).contains("model"));
}

TEST_CASE("camera impacts reach Unity with the preview's own moments and waves", "[unity][impact]") {
    Effect effect = single([](Layer&) {});
    IdGenerator ids(77);
    Module m = makeModule(*Registry::builtin().findModule("impact"), ids.next());
    *m.find("shake") = 0.3;
    *m.find("flash") = 0.8;
    effect.layers[0].modules.push_back(m);
    const J root = describe(effect);
    REQUIRE(root.contains("impacts"));
    const J hit = root["impacts"][0];
    const auto events = vfx::editor::impactEvents(effect);
    REQUIRE(events.size() == 1);
    CHECK(hit["time"].get<double>() == Catch::Approx(events[0].time));
    CHECK(hit["shake"].get<double>() == Catch::Approx(0.3));
    CHECK(hit["flash"].get<double>() == Catch::Approx(0.8));
    CHECK(hit["flashBehind"] == true);
    REQUIRE(hit["phases"].size() == 9);
    CHECK(hit["phases"][4].get<double>() == Catch::Approx(events[0].phase[4]).margin(1e-6));
    // No impact, no list.
    CHECK_FALSE(describe(single([](Layer&) {})).contains("impacts"));
    // The script is shipped and the importer uses it.
    bool script = false, used = false;
    for (const UnityFile& f : unityHelperSources()) {
        script = script || (f.path == "Runtime/VFXForgeImpact.cs" && f.text.find("class VFXForgeImpact") != std::string::npos);
        used = used || (f.path == "Editor/VFXForgeImporter.cs" && f.text.find("AddComponent<VFXForge.VFXForgeImpact>") != std::string::npos);
    }
    CHECK(script);
    CHECK(used);
}

TEST_CASE("keyframed layers reach Unity for the keyframes component", "[unity][keyframes]") {
    IdGenerator ids(3);
    const IdSource newId = [&ids]() { return ids.next(); };
    const Effect effect = makePreset("fly-by-comet", newId).value();
    const auto root = nlohmann::json::parse(unityDescription(effect));
    bool x = false, opacity = false;
    for (const auto& layer : root["layers"]) {
        REQUIRE(layer.contains("keyframes"));
        for (const auto& track : layer["keyframes"]) {
            x = x || (track["channel"] == "x" && track["keys"].size() == 2 && track["keys"][0]["out"] == 1);
            opacity = opacity || track["channel"] == "opacity";
        }
    }
    CHECK(x);
    CHECK(opacity);
    // A layer that is not keyframed carries none.
    const Effect plain = makePreset("fire-blast", newId).value();
    CHECK(unityDescription(plain).find("\"keyframes\"") == std::string::npos);

    bool script = false, used = false, fade = false;
    for (const UnityFile& f : unityHelperSources()) {
        script = script || (f.path == "Runtime/VFXForgeKeyframes.cs" && f.text.find("class VFXForgeKeyframes") != std::string::npos);
        used = used || (f.path == "Editor/VFXForgeImporter.cs" && f.text.find("AddComponent<VFXForge.VFXForgeKeyframes>") != std::string::npos);
        fade = fade || (f.path == "Shaders/VFXForgeParticle.shader" && f.text.find("* _Fade") != std::string::npos);
    }
    CHECK(script);
    CHECK(used);
    CHECK(fade);
}

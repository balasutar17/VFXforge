#include "vfx/editor/Session.h"

#include "vfx/DetMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "vfx/Command.h"
#include "vfx/FileIO.h"
#include "vfx/Metadata.h"
#include "vfx/Path.h"
#include "vfx/editor/Archive.h"
#include "vfx/editor/Presets.h"
#include "vfx/editor/SoundLibrary.h"

#include "EffectTools.h"

namespace vfx::editor {

namespace {

constexpr double kPi = 3.14159265358979323846;

// If the display stalls (the window was hidden, the machine slept), jump to
// the right moment instead of replaying every step in between one by one.
constexpr std::int64_t kMaxStepsPerTick = 30;

Value* property(Layer& layer, const char* type, const char* key) {
    for (auto& m : layer.modules) {
        if (m.type == type) {
            return m.find(key);
        }
    }
    return nullptr;
}

void put(Layer& layer, const char* type, const char* key, Value value) {
    if (Value* slot = property(layer, type, key)) {
        *slot = std::move(value);
    }
}

}  // namespace

Effect makeStarterEffect(const IdSource& newId, bool threeD) {
    Effect effect = makeEmptyEffect(newId, "Untitled", threeD);
    effect.duration = 3.0;
    effect.loop = "loop";
    effect.seed = 1;

    Layer layer = makeBasicEmitter(newId, "Sparks");
    layer.duration = 3.0;
    put(layer, "emission", "rate", Scalar::constant(60.0));
    put(layer, "initial", "lifetime", Scalar::random(0.8, 1.4));
    put(layer, "initial", "speed", Scalar::random(4.5, 7.0));
    put(layer, "initial", "spread", 22.0);
    put(layer, "initial", "size", Scalar::random(0.12, 0.26));
    put(layer, "initial", "color", Color{1.0, 0.45, 0.08, 1.0});
    put(layer, "motion", "gravity", Vec3{0.0, -7.0, 0.0});
    put(layer, "sprite", "blend", std::string("additive"));
    put(layer, "sprite", "glow", 1.6);
    effect.layers.push_back(std::move(layer));
    return effect;
}

// Everything that belongs to one open effect. Replaced as a whole when
// another effect is opened, so nothing can be left pointing at the old one.
struct Session::State {
    Document document;
    CommandStack commands;
    LiveProgram live;
    Simulation simulation;
    PlaybackClock clock;
    RenderFrame frame;

    State(Effect effect, IdGenerator ids)
        : document(std::move(effect), ids),
          commands(document),
          live(document),
          simulation(live.current()),
          clock(document.effect().duration, document.effect().loop == "loop",
                document.effect().frameRate) {
        simulation.extract(frame);
    }
};

Session::Session() { newEffect(false); }

Session::~Session() {
    if (!scratch_.empty()) {
        std::error_code ignored;
        std::filesystem::remove_all(scratch_, ignored);
    }
}

void Session::adopt(Effect effect) {
    state_ = std::make_unique<State>(std::move(effect), IdGenerator::fromEntropy());
    ++generation_;
    images_.clear();
    images_.retryFailed();
    sounds_.clear();
    sounds_.retryFailed();
}

std::filesystem::path Session::projectFolder() const {
    if (!path_.empty()) {
        return path_.parent_path();
    }
    return scratch_;
}

void Session::syncImages() {
    imageProblems_ = images_.sync(effect(), projectFolder());
    soundProblems_ = sounds_.sync(effect(), projectFolder());
}

void Session::ensureScratch() {
    if (path_.empty() && scratch_.empty()) {
        std::error_code error;
        const auto base = std::filesystem::temp_directory_path(error);
        if (error) {
            return;
        }
        IdGenerator ids = IdGenerator::fromEntropy();
        char name[40];
        std::snprintf(name, sizeof name, "unsaved-%016llx",
                      static_cast<unsigned long long>(ids.next().value));
        scratch_ = base / "VFX Forge" / name;
    }
}

Status Session::attachSound(Id layerId, const std::string& relative) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    Id asset;
    for (const Asset& a : effect().assets) {
        if (a.kind == "sound" && a.path == relative) {
            asset = a.id;
        }
    }
    std::vector<CommandPtr> steps;
    if (!asset.valid()) {
        Asset added;
        added.id = state_->document.newId();
        added.kind = "sound";
        added.path = relative;
        asset = added.id;
        steps.push_back(std::make_unique<AddAssetCommand>(std::move(added)));
    }
    const Module* existing = nullptr;
    for (const Module& m : layer->modules) {
        if (m.type == "sound") {
            existing = &m;
        }
    }
    Id previous;
    if (existing) {
        if (const auto* ref = std::get_if<AssetRef>(existing->find("sound"))) {
            previous = ref->id;
        }
        if (previous == asset && steps.empty()) {
            return {};
        }
        steps.push_back(std::make_unique<SetPropertyCommand>(
            Path::property(layerId, existing->id, "sound"), Value(AssetRef{asset})));
    } else {
        Module module = makeModule(*Registry::builtin().findModule("sound"), state_->document.newId());
        *module.find("sound") = AssetRef{asset};
        steps.push_back(std::make_unique<AddModuleCommand>(layerId, std::move(module)));
    }
    if (previous.valid() && previous != asset) {
        int users = 0;
        for (const Layer& l : effect().layers) {
            for (const Module& m : l.modules) {
                if (const auto* ref = m.type == "sound" ? std::get_if<AssetRef>(m.find("sound")) : nullptr) {
                    users += ref->id == previous ? 1 : 0;
                }
            }
        }
        if (users <= 1) {
            steps.push_back(std::make_unique<RemoveAssetCommand>(previous));
        }
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>("Use Sound", std::move(steps)));
    syncImages();
    return pushed;
}

Status Session::useSound(Id layerId, std::string_view originalName, std::string_view wavBytes) {
    if (!findLayer(effect(), layerId)) {
        return makeError("That layer no longer exists.");
    }
    auto decoded = decodeSound(wavBytes);
    if (!decoded) {
        return decoded.error();
    }
    ensureScratch();
    const std::string relative = soundAssetPath(originalName, wavBytes);
    const std::filesystem::path target = projectFolder() / pathFromUtf8(relative);
    std::error_code error;
    if (!std::filesystem::exists(target, error)) {
        std::filesystem::create_directories(target.parent_path(), error);
        if (Status written = writeFileAtomic(target, wavBytes); !written) {
            return written;
        }
    }
    return attachSound(layerId, relative);
}

Status Session::useLibrarySound(Id layerId, std::string_view soundId) {
    if (!findLibrarySound(soundId)) {
        return makeError("There is no library sound called \"" + std::string(soundId) + "\".");
    }
    ensureScratch();
    // The file is made on the next sync, from the library itself.
    return attachSound(layerId, librarySoundPath(soundId));
}

Status Session::setKeys(Id layerId, std::string_view channel, std::vector<Keyframe> keys, std::string label) {
    return state_->commands.push(
        std::make_unique<SetTrackCommand>(layerId, std::string(channel), std::move(keys), std::move(label)));
}

Status Session::addModuleOfType(Id layerId, std::string_view type, std::string label) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    const ModuleTypeDesc* desc = Registry::builtin().findModule(type);
    if (!desc) {
        return makeError("There is no module of that kind.");
    }
    for (const Module& m : layer->modules) {
        if (m.type == type) {
            return {};
        }
    }
    Module module = makeModule(*desc, state_->document.newId());
    std::vector<CommandPtr> steps;
    steps.push_back(std::make_unique<AddModuleCommand>(layerId, std::move(module)));
    return state_->commands.push(std::make_unique<CompositeCommand>(std::move(label), std::move(steps)));
}

Status Session::clearModuleOfType(Id layerId, std::string_view type, std::string label) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    std::vector<CommandPtr> steps;
    for (const Module& m : layer->modules) {
        if (m.type == type) {
            steps.push_back(std::make_unique<RemoveModuleCommand>(layerId, m.id));
        }
    }
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(std::move(label), std::move(steps)));
}

Status Session::addImpact(Id layerId) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    for (const Module& m : layer->modules) {
        if (m.type == "impact") {
            return {};
        }
    }
    Module module = makeModule(*Registry::builtin().findModule("impact"), state_->document.newId());
    std::vector<CommandPtr> steps;
    steps.push_back(std::make_unique<AddModuleCommand>(layerId, std::move(module)));
    return state_->commands.push(std::make_unique<CompositeCommand>("Add Camera Impact", std::move(steps)));
}

Status Session::clearImpact(Id layerId) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    std::vector<CommandPtr> steps;
    for (const Module& m : layer->modules) {
        if (m.type == "impact") {
            steps.push_back(std::make_unique<RemoveModuleCommand>(layerId, m.id));
        }
    }
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(std::make_unique<CompositeCommand>("Remove Camera Impact", std::move(steps)));
}

Status Session::clearSound(Id layerId) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    const Module* sound = nullptr;
    for (const Module& m : layer->modules) {
        if (m.type == "sound") {
            sound = &m;
        }
    }
    if (!sound) {
        return {};
    }
    std::vector<CommandPtr> steps;
    steps.push_back(std::make_unique<RemoveModuleCommand>(layerId, sound->id));
    if (const auto* ref = std::get_if<AssetRef>(sound->find("sound")); ref && ref->id.valid()) {
        int users = 0;
        for (const Layer& l : effect().layers) {
            for (const Module& m : l.modules) {
                if (const auto* r = m.type == "sound" ? std::get_if<AssetRef>(m.find("sound")) : nullptr) {
                    users += r->id == ref->id ? 1 : 0;
                }
            }
        }
        if (users <= 1) {
            steps.push_back(std::make_unique<RemoveAssetCommand>(ref->id));
        }
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>("Remove Sound", std::move(steps)));
    syncImages();
    return pushed;
}

namespace {

const Module* spriteOf(const Layer& layer) {
    for (const auto& m : layer.modules) {
        if (m.type == "sprite") {
            return &m;
        }
    }
    return nullptr;
}

}  // namespace

Status Session::useImage(Id layerId, std::string_view originalName, std::string_view pngBytes) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    const Module* sprite = spriteOf(*layer);
    if (!sprite) {
        return makeError("This layer is not drawn, so it can't show a picture.");
    }
    auto decoded = decodePng(pngBytes);
    if (!decoded) {
        return decoded.error();
    }

    // Unsaved effects keep their pictures in a scratch folder until saved.
    if (path_.empty() && scratch_.empty()) {
        std::error_code error;
        const auto base = std::filesystem::temp_directory_path(error);
        if (error) {
            return makeError("There is nowhere to keep the picture.", error.message());
        }
        IdGenerator ids = IdGenerator::fromEntropy();
        char name[40];
        std::snprintf(name, sizeof name, "unsaved-%016llx",
                      static_cast<unsigned long long>(ids.next().value));
        scratch_ = base / "VFX Forge" / name;
    }
    const std::string relative = imageAssetPath(originalName, pngBytes);
    const std::filesystem::path target = projectFolder() / pathFromUtf8(relative);
    std::error_code error;
    if (!std::filesystem::exists(target, error)) {
        std::filesystem::create_directories(target.parent_path(), error);
        if (Status written = writeFileAtomic(target, pngBytes); !written) {
            return written;
        }
    }

    // The same picture already in the effect is used again, not added twice.
    Id asset;
    for (const Asset& a : effect().assets) {
        if (a.kind == "texture" && a.path == relative) {
            asset = a.id;
        }
    }
    std::vector<CommandPtr> steps;
    if (!asset.valid()) {
        Asset added;
        added.id = state_->document.newId();
        added.kind = "texture";
        added.path = relative;
        asset = added.id;
        steps.push_back(std::make_unique<AddAssetCommand>(std::move(added)));
    }
    const Id previous = std::get_if<AssetRef>(sprite->find("texture"))
                            ? std::get<AssetRef>(*sprite->find("texture")).id
                            : Id{};
    if (steps.empty() && previous == asset) {
        return {};  // already showing this picture
    }
    steps.push_back(std::make_unique<SetPropertyCommand>(
        Path::property(layerId, sprite->id, "texture"), Value(AssetRef{asset})));
    if (previous.valid() && previous != asset) {
        // Dropped only if nothing else uses it; checked when the step runs.
        int users = 0;
        for (const Layer& l : effect().layers) {
            if (const Module* s = spriteOf(l)) {
                if (const auto* ref = std::get_if<AssetRef>(s->find("texture"))) {
                    users += ref->id == previous ? 1 : 0;
                }
            }
        }
        if (users <= 1) {
            steps.push_back(std::make_unique<RemoveAssetCommand>(previous));
        }
    }
    auto image = std::make_shared<const Image>(std::move(decoded.value()));
    Status pushed = state_->commands.push(
        std::make_unique<CompositeCommand>("Use Picture", std::move(steps)));
    if (pushed) {
        images_.put(asset, std::move(image), relative);
        syncImages();
    }
    return pushed;
}

Status Session::clearImage(Id layerId) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    const Module* sprite = spriteOf(*layer);
    const auto* ref = sprite ? std::get_if<AssetRef>(sprite->find("texture")) : nullptr;
    if (!ref || !ref->id.valid()) {
        return {};
    }
    const Id previous = ref->id;
    std::vector<CommandPtr> steps;
    steps.push_back(std::make_unique<SetPropertyCommand>(
        Path::property(layerId, sprite->id, "texture"), Value(AssetRef{})));
    int users = 0;
    for (const Layer& l : effect().layers) {
        if (const Module* s = spriteOf(l)) {
            if (const auto* r = std::get_if<AssetRef>(s->find("texture"))) {
                users += r->id == previous ? 1 : 0;
            }
        }
    }
    if (users <= 1) {
        steps.push_back(std::make_unique<RemoveAssetCommand>(previous));
    }
    Status pushed = state_->commands.push(
        std::make_unique<CompositeCommand>("Use Shape", std::move(steps)));
    syncImages();
    return pushed;
}

void Session::newEffect(bool threeD) {
    IdGenerator ids = IdGenerator::fromEntropy();
    const IdSource newId = [&ids]() { return ids.next(); };
    adopt(makeStarterEffect(newId, threeD));
    path_.clear();
    readOnly_ = false;
    notes_.clear();
    state_->clock.play();
}

Status Session::openPreset(std::string_view presetId) {
    IdGenerator ids = IdGenerator::fromEntropy();
    const IdSource newId = [&ids]() { return ids.next(); };
    auto made = makePreset(presetId, newId);
    if (!made) {
        return made.error();
    }
    adopt(std::move(made.value()));
    path_.clear();
    readOnly_ = false;
    notes_.clear();
    state_->clock.play();
    return {};
}

// Copies the pictures and sounds an effect uses from one folder into
// another, leaving any that is already there.
static void copyAssetFiles(const std::filesystem::path& from, const std::filesystem::path& to, const Effect& effect) {
    if (from.empty() || to.empty() || from == to) {
        return;
    }
    for (const Asset& asset : effect.assets) {
        const auto source = from / pathFromUtf8(asset.path);
        const auto target = to / pathFromUtf8(asset.path);
        std::error_code error;
        if (std::filesystem::exists(target, error) || !std::filesystem::exists(source, error)) {
            continue;
        }
        auto bytes = readFile(source);
        if (!bytes) {
            continue;
        }
        std::filesystem::create_directories(target.parent_path(), error);
        (void)writeFileAtomic(target, bytes.value());
    }
}

Status Session::openEffectCopy(Effect effect, const std::filesystem::path& assetFolder) {
    path_.clear();
    scratch_.clear();
    ensureScratch();
    copyAssetFiles(assetFolder, scratch_, effect);
    adopt(std::move(effect));
    readOnly_ = false;
    notes_.clear();
    state_->clock.play();
    return {};
}

Status Session::open(const std::filesystem::path& path) {
    auto loaded = loadEffect(path);
    if (!loaded) {
        return loaded.error();
    }
    LoadedEffect& file = loaded.value();
    adopt(std::move(file.effect));
    path_ = path;
    readOnly_ = file.readOnly;
    notes_ = std::move(file.diagnostics);
    state_->clock.play();
    return {};
}

Status Session::save() {
    if (path_.empty()) {
        return makeError("This effect has not been saved yet. Choose where to save it.");
    }
    return saveAs(path_);
}

Status Session::saveAs(const std::filesystem::path& path) {
    if (readOnly_ && path == path_) {
        return makeError(
            "This file was made by a newer version of VFX Forge, so it cannot be saved over. "
            "Use Save As to keep a copy.");
    }
    // Pictures travel with the effect: copy any the new folder lacks.
    const std::filesystem::path from = projectFolder();
    const std::filesystem::path to = path.parent_path();
    if (from != to) {
        for (const Asset& asset : effect().assets) {
            const auto source = from / pathFromUtf8(asset.path);
            const auto target = to / pathFromUtf8(asset.path);
            std::error_code error;
            if (std::filesystem::exists(target, error)) {
                continue;
            }
            if (from.empty() || !std::filesystem::exists(source, error)) {
                // A library sound is made again rather than copied.
                if (const std::string id = librarySoundId(asset.path); !id.empty()) {
                    if (auto made = makeLibrarySound(id)) {
                        std::filesystem::create_directories(target.parent_path(), error);
                        (void)writeFileAtomic(target, encodeWav(made.value()));
                    }
                }
                continue;
            }
            auto bytes = readFile(source);
            if (!bytes) {
                return makeError("A picture could not be copied next to the effect.",
                                 bytes.error().message);
            }
            std::filesystem::create_directories(target.parent_path(), error);
            if (Status copied = writeFileAtomic(target, bytes.value()); !copied) {
                return makeError("A picture could not be copied next to the effect.",
                                 copied.error().message);
            }
        }
    }
    if (Status saved = saveEffect(path, effect()); !saved) {
        return saved;
    }
    path_ = path;
    images_.retryFailed();
    sounds_.retryFailed();
    readOnly_ = false;
    state_->commands.markSaved();
    return {};
}

bool Session::dirty() const { return state_->commands.isDirty(); }

const Effect& Session::effect() const { return state_->document.effect(); }
Document& Session::document() { return state_->document; }
CommandStack& Session::commands() { return state_->commands; }
const CommandStack& Session::commands() const { return state_->commands; }

Status Session::set(const Path& path, Value value) {
    return state_->commands.push(std::make_unique<SetPropertyCommand>(path, std::move(value)));
}

Status Session::addEmitter(std::string name, Id* created) {
    Document& doc = state_->document;
    const IdSource newId = [&doc]() { return doc.newId(); };
    Layer layer = makeBasicEmitter(newId, std::move(name));
    layer.duration = effect().duration;
    const Id id = layer.id;
    Status pushed = state_->commands.push(std::make_unique<AddLayerCommand>(std::move(layer)));
    if (pushed && created) {
        *created = id;
    }
    return pushed;
}

Status Session::removeLayer(Id layer) {
    return state_->commands.push(std::make_unique<RemoveLayerCommand>(layer));
}

Status Session::addPreset(std::string_view presetId, int* added) {
    Document& doc = state_->document;
    const IdSource newId = [&doc]() { return doc.newId(); };
    auto made = makePreset(presetId, newId);
    if (!made) {
        return made.error();
    }
    const PresetInfo* info = findPreset(presetId);
    return addEffectAsGroup(std::move(made.value()), info ? info->name : std::string("Preset"), {}, added);
}

Status Session::addEffectAsGroup(Effect madeEffect, const std::string& groupName,
                                 const std::filesystem::path& assetFolder, int* added) {
    Result<Effect> made = std::move(madeEffect);
    // The group's name: the effect's, numbered when it is there already.
    const std::string base = cleanGroupName(groupName.empty() ? std::string("Effect") : groupName);
    if (!assetFolder.empty() && !made.value().assets.empty()) {
        ensureScratch();
        copyAssetFiles(assetFolder, projectFolder(), made.value());
    }
    const std::vector<std::string> existing = groups();
    std::string group = base;
    for (int n = 2; std::find(existing.begin(), existing.end(), group) != existing.end(); ++n) {
        group = base + " " + std::to_string(n);
    }
    std::vector<CommandPtr> steps;
    // The preset's sounds and pictures come too; one this effect already has
    // (the same file) is used again rather than added twice.
    std::map<std::uint64_t, Id> same;
    for (const Asset& asset : made.value().assets) {
        Id existingAsset;
        for (const Asset& a : effect().assets) {
            if (a.path == asset.path && a.kind == asset.kind) {
                existingAsset = a.id;
            }
        }
        if (existingAsset.valid()) {
            same[asset.id.value] = existingAsset;
        } else {
            steps.push_back(std::make_unique<AddAssetCommand>(asset));
        }
    }
    // A loop added to a loop that lasts a whole number of times as long is
    // played that many times over, so it does not stop part way through.
    const double length = made.value().duration;
    const double times = effect().duration / length;
    const int repeats = static_cast<int>(std::lround(times));
    if (effect().loop == "loop" && made.value().loop == "loop" && repeats >= 2 && std::fabs(times - repeats) < 1e-3) {
        for (Layer& layer : made.value().layers) {
            if (layer.start > 1e-9 || std::fabs(layer.duration - length) > 1e-6) {
                continue;
            }
            layer.duration = effect().duration;
            if (BurstList* bursts = tools::property<BurstList>(layer, "emission", "bursts")) {
                const std::vector<Burst> once = bursts->items;
                for (int n = 1; n < repeats; ++n) {
                    for (Burst b : once) {
                        b.time += n * length;
                        bursts->items.push_back(b);
                    }
                }
            }
        }
    }
    int count = 0;
    for (Layer& layer : made.value().layers) {
        for (Module& m : layer.modules) {
            for (Value& v : m.values) {
                if (auto* ref = std::get_if<AssetRef>(&v)) {
                    if (const auto it = same.find(ref->id.value); it != same.end()) {
                        ref->id = it->second;
                    }
                }
            }
        }
        layer.group = group;
        steps.push_back(std::make_unique<AddLayerCommand>(std::move(layer)));
        ++count;
    }
    if (made.value().duration > effect().duration + 1e-9) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("duration"), Value(made.value().duration)));
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>("Add " + base, std::move(steps)));
    if (pushed && added) {
        *added = count;
    }
    return pushed;
}

std::vector<std::string> Session::groups() const { return groupPaths(effect()); }

// ------------------------------------------------------------ the target

std::shared_ptr<const Image> Session::targetImage() const {
    const Asset* asset = findAsset(effect(), effect().target.id);
    if (!asset) {
        return nullptr;
    }
    auto bytes = readFile(projectFolder() / pathFromUtf8(asset->path));
    if (!bytes) {
        return nullptr;
    }
    auto decoded = decodePng(bytes.value());
    if (!decoded) {
        return nullptr;
    }
    return std::make_shared<const Image>(std::move(decoded.value()));
}

Result<Silhouette> Session::targetSilhouette() const {
    const auto image = targetImage();
    if (!image) {
        return makeError(effect().target.id.valid() ? "The target's picture could not be read." : "There is no target.");
    }
    return traceSilhouette(*image, effect().targetWidth);
}

namespace {

// The steps that make each layer follow an outline at a position.
void fitSteps(const Effect& e, const std::vector<Id>& ids, const PointList& outline, const Vec3& at, bool turnOn,
              std::vector<CommandPtr>& steps) {
    for (const Id id : ids) {
        const Layer* layer = findLayer(e, id);
        const Module* shape = layer ? tools::moduleOf(*layer, "shape") : nullptr;
        if (!shape) {
            continue;
        }
        auto set = [&](const char* key, Value v) {
            const Value* now = shape->find(key);
            if (now && !(*now == v)) {
                steps.push_back(std::make_unique<SetPropertyCommand>(Path::property(id, shape->id, key), std::move(v)));
            }
        };
        if (turnOn) {
            set("shape", Value(std::string("path")));
            set("fitTarget", Value(true));
            set("closed", Value(true));
        }
        set("path", Value(outline));
        set("offset", Value(e.space == "3d" ? at : Vec3{at.x, at.y, 0.0}));
    }
}

std::vector<Id> fittedLayers(const Effect& e) {
    std::vector<Id> ids;
    for (const Layer& l : e.layers) {
        if (const Module* shape = tools::moduleOf(l, "shape")) {
            const Value* fit = shape->find("fitTarget");
            if (fit && std::holds_alternative<bool>(*fit) && std::get<bool>(*fit)) {
                ids.push_back(l.id);
            }
        }
    }
    return ids;
}

}  // namespace

Status Session::setTarget(std::string_view originalName, std::string_view pngBytes, double width) {
    auto decoded = decodePng(pngBytes);
    if (!decoded) {
        return decoded.error();
    }
    const double w = width > 0.0 ? width : effect().targetWidth;
    auto traced = traceSilhouette(decoded.value(), w);
    if (!traced) {
        return traced.error();
    }
    ensureScratch();
    const std::string relative = imageAssetPath(originalName, pngBytes);
    const std::filesystem::path file = projectFolder() / pathFromUtf8(relative);
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        std::filesystem::create_directories(file.parent_path(), error);
        if (Status written = writeFileAtomic(file, pngBytes); !written) {
            return written;
        }
    }
    std::vector<CommandPtr> steps;
    Id asset;
    for (const Asset& a : effect().assets) {
        if (a.kind == "texture" && a.path == relative) {
            asset = a.id;
        }
    }
    if (!asset.valid()) {
        Asset added;
        added.id = state_->document.newId();
        added.kind = "texture";
        added.path = relative;
        asset = added.id;
        steps.push_back(std::make_unique<AddAssetCommand>(std::move(added)));
    }
    steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("target"), Value(AssetRef{asset})));
    if (w != effect().targetWidth) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("targetWidth"), Value(w)));
    }
    fitSteps(effect(), fittedLayers(effect()), traced.value().outline, effect().targetPosition, false, steps);
    return state_->commands.push(std::make_unique<CompositeCommand>("Set Target", std::move(steps)));
}

Status Session::clearTarget() {
    if (!effect().target.id.valid()) {
        return {};
    }
    std::vector<CommandPtr> steps;
    steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("target"), Value(AssetRef{})));
    return state_->commands.push(std::make_unique<CompositeCommand>("Remove Target", std::move(steps)));
}

Status Session::placeTarget(double width, const Vec3& position) {
    if (!(width > 0.0)) {
        return makeError("The target needs a width above 0.");
    }
    std::vector<CommandPtr> steps;
    if (width != effect().targetWidth) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("targetWidth"), Value(width)));
    }
    if (!(position == effect().targetPosition)) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("targetPosition"), Value(position)));
    }
    if (steps.empty()) {
        return {};
    }
    if (const auto image = targetImage()) {
        auto traced = traceSilhouette(*image, width);
        if (traced) {
            fitSteps(effect(), fittedLayers(effect()), traced.value().outline, position, false, steps);
        }
    }
    return state_->commands.push(std::make_unique<CompositeCommand>("Place Target", std::move(steps)));
}

Status Session::fitToTarget(const std::vector<Id>& layers) {
    auto traced = targetSilhouette();
    if (!traced) {
        return traced.error();
    }
    std::vector<CommandPtr> steps;
    fitSteps(effect(), layers, traced.value().outline, effect().targetPosition, true, steps);
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(std::make_unique<CompositeCommand>("Fit to Target", std::move(steps)));
}

namespace {

// The commands that turn `before` into `after`: one for each value of each
// module that differs.
void changesTo(const Layer& before, const Layer& after, std::vector<CommandPtr>& steps) {
    for (std::size_t m = 0; m < before.modules.size() && m < after.modules.size(); ++m) {
        const Module& a = before.modules[m];
        const Module& b = after.modules[m];
        if (!a.desc || a.id != b.id) {
            continue;
        }
        for (std::size_t i = 0; i < a.values.size() && i < b.values.size(); ++i) {
            if (!(a.values[i] == b.values[i])) {
                steps.push_back(std::make_unique<SetPropertyCommand>(
                    Path::property(before.id, a.id, a.desc->properties[i].key), b.values[i]));
            }
        }
    }
}

std::string groupStep(const char* verb, std::string_view group) {
    return std::string(verb) + " " + std::string(group);
}

}  // namespace

Status Session::moveGroup(std::string_view group, double dx, double dy, double dz) {
    Selection chosen;
    chosen.groups.push_back(std::string(group));
    const ResolvedSelection r = resolveSelection(effect(), chosen);
    if (r.empty()) {
        return makeError(r.locked.empty() ? "There is no group called that to move." : "That group is locked.");
    }
    LayerTransform t;
    t.move = Vec3{dx, dy, dz};
    return transformLayers(r.targets, t, groupStep("Move", groupName(group)));
}

Status Session::delayGroup(std::string_view group, double seconds) {
    std::vector<CommandPtr> steps;
    double end = effect().duration;
    bool any = false;
    // A loop keeps its length, so everything else in it still joins up: a
    // layer that would now run past the end is cut off there. An effect that
    // plays once grows instead.
    const bool loops = effect().loop == "loop";
    for (const Layer& layer : effect().layers) {
        if (!inGroup(layer, group) || layer.locked) {
            continue;
        }
        any = true;
        const double start = std::min(std::max(0.0, layer.start + seconds), loops ? effect().duration - 0.05 : 3600.0);
        if (start == layer.start) {
            continue;
        }
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layer.id, "start"), Value(start)));
        if (loops && start + layer.duration > effect().duration) {
            steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layer.id, "duration"),
                                                                 Value(effect().duration - start)));
        }
        end = std::max(end, start + layer.duration);
    }
    if (loops) {
        end = effect().duration;
    }
    if (!any) {
        return makeError("There is no group called that to delay.");
    }
    if (steps.empty()) {
        return {};  // already at the very start
    }
    if (end > effect().duration + 1e-9) {
        steps.insert(steps.begin(),
                     std::make_unique<SetPropertyCommand>(Path::effect("duration"), Value(std::ceil(end * 1000.0 - 1e-6) / 1000.0)));
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(groupStep("Delay", group), std::move(steps)));
}

Status Session::sizeGroup(std::string_view group, double factor) {
    if (!(factor > 0.0)) {
        return makeError("A group can only be made larger or smaller.");
    }
    Selection chosen;
    chosen.groups.push_back(std::string(group));
    const ResolvedSelection r = resolveSelection(effect(), chosen);
    if (r.empty()) {
        return makeError(r.locked.empty() ? "There is no group called that to size." : "That group is locked.");
    }
    // About the middle of its emitters, which stays where it is.
    LayerTransform t;
    t.pivot = pivotOf(r.targets);
    t.factor = factor;
    return transformLayers(r.targets, t, groupStep(factor > 1.0 ? "Enlarge" : "Shrink", groupName(group)));
}

Status Session::setGroupEnabled(std::string_view group, bool enabled) {
    std::vector<CommandPtr> steps;
    for (const Layer& layer : effect().layers) {
        if (inGroup(layer, group) && layer.enabled != enabled) {
            steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layer.id, "enabled"), Value(enabled)));
        }
    }
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(
        std::make_unique<CompositeCommand>(groupStep(enabled ? "Show" : "Hide", group), std::move(steps)));
}

Status Session::setGroupLocked(std::string_view group, bool locked) {
    std::vector<CommandPtr> steps;
    bool any = false;
    for (const Layer& layer : effect().layers) {
        if (inGroup(layer, group)) {
            any = true;
            if (layer.locked != locked) {
                steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layer.id, "locked"), Value(locked)));
            }
        }
    }
    if (!any) {
        return makeError("There is no group called that.");
    }
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(
        std::make_unique<CompositeCommand>(groupStep(locked ? "Lock" : "Unlock", groupName(group)), std::move(steps)));
}

Status Session::removeGroup(std::string_view group) {
    std::vector<CommandPtr> steps;
    for (const Layer& layer : effect().layers) {
        if (inGroup(layer, group)) {
            steps.push_back(std::make_unique<RemoveLayerCommand>(layer.id));
        }
    }
    if (steps.empty()) {
        return makeError("There is no group called that to remove.");
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(groupStep("Remove", group), std::move(steps)));
}

Status Session::ungroup(std::string_view group) {
    // One level: the group's own layers go up to its parent, and groups
    // inside it become groups of the parent.
    const std::string parent = parentGroup(group);
    std::vector<CommandPtr> steps;
    for (const Layer& layer : effect().layers) {
        if (!inGroup(layer, group)) {
            continue;
        }
        const std::string rest = layer.group.size() > group.size() ? layer.group.substr(group.size() + 1) : std::string();
        std::string next = parent;
        if (!rest.empty()) {
            next = next.empty() ? rest : next + "/" + rest;
        }
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layer.id, "group"), Value(next)));
    }
    if (steps.empty()) {
        return makeError("There is no group called that.");
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(groupStep("Ungroup", groupName(group)), std::move(steps)));
}

Status Session::groupLayers(const std::vector<Id>& layers, std::string_view name, std::string* made) {
    std::vector<Id> chosen;
    for (const Layer& layer : effect().layers) {  // in the effect's order
        if (std::find(layers.begin(), layers.end(), layer.id) != layers.end()) {
            chosen.push_back(layer.id);
        }
    }
    if (chosen.empty()) {
        return makeError("Select the layers to put in a group first.");
    }
    // The new group goes inside the deepest group they all share.
    std::string shared = findLayer(effect(), chosen.front())->group;
    for (const Id id : chosen) {
        const Layer& l = *findLayer(effect(), id);
        while (!shared.empty() && !inGroup(l, shared)) {
            shared = parentGroup(shared);
        }
    }
    const std::string base = cleanGroupName(name);
    const std::vector<std::string> existing = groups();
    std::string path;
    for (int n = 1;; ++n) {
        const std::string leaf = n == 1 ? base : base + " " + std::to_string(n);
        path = shared.empty() ? leaf : shared + "/" + leaf;
        if (std::find(existing.begin(), existing.end(), path) == existing.end()) {
            break;
        }
    }
    std::vector<CommandPtr> steps;
    // Together in the list, where the first of them is.
    std::vector<Id> order;
    for (const Layer& l : effect().layers) {
        order.push_back(l.id);
    }
    std::vector<Id> wanted;
    const std::size_t at = static_cast<std::size_t>(layerIndex(effect(), chosen.front()));
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (i == at) {
            wanted.insert(wanted.end(), chosen.begin(), chosen.end());
        }
        if (std::find(chosen.begin(), chosen.end(), order[i]) == chosen.end()) {
            wanted.push_back(order[i]);
        }
    }
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (order[i] != wanted[i]) {
            const auto from = std::find(order.begin(), order.end(), wanted[i]);
            const Id moving = *from;
            order.erase(from);
            order.insert(order.begin() + static_cast<std::ptrdiff_t>(i), moving);
            steps.push_back(std::make_unique<MoveLayerCommand>(moving, static_cast<int>(i)));
        }
    }
    for (const Id id : chosen) {
        // Out of any group of its own below the shared one, into the new one.
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(id, "group"), Value(path)));
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>("Group " + groupName(path), std::move(steps)));
    if (pushed && made) {
        *made = path;
    }
    return pushed;
}

ResolvedSelection Session::resolve(const Selection& selection) const { return resolveSelection(effect(), selection); }

Vec3 Session::pivotOf(const std::vector<Id>& layers) const {
    std::vector<const Layer*> found;
    for (const Id id : layers) {
        if (const int i = layerIndex(effect(), id); i >= 0) {
            found.push_back(&effect().layers[static_cast<std::size_t>(i)]);
        }
    }
    return middleOf(found);
}

namespace {

// The commands that turn each of `from` into its transformed self.
std::vector<CommandPtr> transformSteps(const std::vector<Layer>& from, const LayerTransform& t, bool threeD,
                                       const Effect& now) {
    std::vector<CommandPtr> steps;
    // Found by ID once: an effect may have hundreds of layers.
    std::unordered_map<std::uint64_t, std::size_t> where;
    where.reserve(now.layers.size());
    for (std::size_t k = 0; k < now.layers.size(); ++k) {
        where.emplace(now.layers[k].id.value, k);
    }
    for (const Layer& original : from) {
        const auto found = where.find(original.id.value);
        const int i = found == where.end() ? -1 : static_cast<int>(found->second);
        if (i < 0) {
            continue;
        }
        changesTo(now.layers[static_cast<std::size_t>(i)], transformLayer(original, t, threeD), steps);
    }
    return steps;
}

}  // namespace

Status Session::transformLayers(const std::vector<Id>& layers, const LayerTransform& t, std::string stepName) {
    std::vector<Layer> from;
    for (const Id id : layers) {
        if (const int i = layerIndex(effect(), id); i >= 0) {
            from.push_back(effect().layers[static_cast<std::size_t>(i)]);
        }
    }
    if (from.empty()) {
        return makeError("There is nothing selected to change.");
    }
    std::vector<CommandPtr> steps = transformSteps(from, t, effect().space == "3d", effect());
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(std::move(stepName), std::move(steps)));
}

Status Session::beginTransform(const std::vector<Id>& layers, std::string stepName) {
    cancelTransform();
    endEdit();
    for (const Id id : layers) {
        if (const int i = layerIndex(effect(), id); i >= 0) {
            transformFrom_.push_back(effect().layers[static_cast<std::size_t>(i)]);
        }
    }
    if (transformFrom_.empty()) {
        return makeError("There is nothing selected to change.");
    }
    transformName_ = std::move(stepName);
    state_->commands.beginTransaction(transformName_);
    return {};
}

Status Session::updateTransform(const LayerTransform& t) {
    if (transformFrom_.empty()) {
        return makeError("Nothing is being changed.");
    }
    // Back to where the drag began, then the whole change from there.
    state_->commands.cancelTransaction();
    state_->commands.beginTransaction(transformName_);
    // As one command, so the step keeps the drag's name ("Turn Orbs").
    std::vector<CommandPtr> steps = transformSteps(transformFrom_, t, effect().space == "3d", effect());
    if (steps.empty()) {
        return {};
    }
    return state_->commands.push(std::make_unique<CompositeCommand>(transformName_, std::move(steps)));
}

void Session::endTransform() {
    if (transformFrom_.empty()) {
        return;
    }
    transformFrom_.clear();
    endEdit();
}

void Session::cancelTransform() {
    if (transformFrom_.empty()) {
        return;
    }
    transformFrom_.clear();
    state_->commands.cancelTransaction();
}

Status Session::undo() { return state_->commands.undo(); }
Status Session::redo() { return state_->commands.redo(); }

void Session::beginEdit(std::string name) { state_->commands.beginTransaction(std::move(name)); }

void Session::endEdit() {
    if (state_->commands.inTransaction()) {
        state_->commands.endTransaction();
    }
}

namespace {

// A control the layer does not list but gets all the same: one for every
// property marked Simple that no listed control drives. This is how a
// control added in a later version (Lie Flat, Turbulence, Dissolve) reaches
// an effect saved by an earlier one, without anything being written into
// the artist's file. Its ID is worked out from the module's and the
// property's name, so it is the same every time.
struct ImpliedControl {
    Id id;
    Id module;
    const PropertyDesc* desc = nullptr;
    Value value;
};

Id impliedId(Id module, std::string_view key) {
    std::uint64_t h = module.value ^ 0x53696D706C65ull;
    for (const char c : key) {
        h = det::mix64(h ^ static_cast<unsigned char>(c));
    }
    return Id{h | 1ull};
}

std::vector<ImpliedControl> impliedControls(const Layer& layer) {
    std::vector<ImpliedControl> out;
    for (const Module& module : layer.modules) {
        if (!module.known()) {
            continue;
        }
        for (std::size_t i = 0; i < module.desc->properties.size(); ++i) {
            const PropertyDesc& desc = module.desc->properties[i];
            if (desc.level != Level::Simple) {
                continue;
            }
            bool listed = false;
            for (const SimpleControl& control : layer.controls) {
                for (const ControlTarget& target : control.targets) {
                    listed = listed || (target.module == module.id && target.property == desc.key);
                }
            }
            if (!listed) {
                out.push_back(ImpliedControl{impliedId(module.id, desc.key), module.id, &desc, module.values[i]});
            }
        }
    }
    return out;
}

}  // namespace

std::vector<ControlView> Session::properties(Id layerId) const {
    std::vector<ControlView> out;
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return out;
    }
    const ModuleTypeDesc& fields = Registry::builtin().layerFields();
    for (const char* key : {"start", "duration"}) {
        const PropertyDesc* desc = fields.find(key);
        if (!desc) {
            continue;
        }
        ControlView view;
        view.layer = layerId;
        view.control = impliedId(layerId, key);
        view.desc = desc;
        view.label = std::string_view(key) == "start" ? "Starts At" : "Length";
        view.value = std::string_view(key) == "start" ? layer->start : layer->duration;
        view.section = "Timing";
        out.push_back(std::move(view));
    }
    for (const Module& module : layer->modules) {
        if (!module.known()) {
            continue;
        }
        for (std::size_t i = 0; i < module.desc->properties.size(); ++i) {
            const PropertyDesc& desc = module.desc->properties[i];
            ControlView view;
            view.layer = layerId;
            view.control = impliedId(module.id, desc.key);
            view.label = desc.label;
            view.desc = &desc;
            view.value = module.values[i];
            view.section = module.desc->label;
            view.moduleType = module.type;
            out.push_back(std::move(view));
        }
    }
    return out;
}

std::vector<ControlView> Session::controls(Id layerId) const {
    std::vector<ControlView> out;
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return out;
    }
    out.reserve(layer->controls.size());
    // Which module each control in the list drives, to put implied ones
    // beside their own kind.
    std::vector<Id> drives;
    for (const SimpleControl& control : layer->controls) {
        ControlView view;
        view.layer = layerId;
        view.control = control.id;
        view.label = control.label;
        Id driven;
        if (!control.targets.empty()) {
            const ControlTarget& target = control.targets.front();
            driven = target.module;
            const Module* module = findModule(*layer, target.module);
            if (module && module->known()) {
                view.section = module->desc->label;
                view.moduleType = module->type;
                const int index = module->desc->indexOf(target.property);
                if (index >= 0) {
                    const auto i = static_cast<std::size_t>(index);
                    view.desc = &module->desc->properties[i];
                    view.value = module->values[i];
                }
            }
        }
        out.push_back(std::move(view));
        drives.push_back(driven);
    }
    for (ImpliedControl& implied : impliedControls(*layer)) {
        ControlView view;
        view.layer = layerId;
        view.control = implied.id;
        view.label = implied.desc->label;
        view.desc = implied.desc;
        view.value = std::move(implied.value);
        if (const Module* module = findModule(*layer, implied.module)) {
            view.section = module->desc->label;
            view.moduleType = module->type;
        }
        // After the last control for the same module; at the end when there
        // is none.
        std::size_t at = out.size();
        for (std::size_t i = out.size(); i > 0; --i) {
            if (drives[i - 1] == implied.module) {
                at = i;
                break;
            }
        }
        out.insert(out.begin() + static_cast<std::ptrdiff_t>(at), std::move(view));
        drives.insert(drives.begin() + static_cast<std::ptrdiff_t>(at), implied.module);
    }
    return out;
}

Status Session::setControl(Id layerId, Id controlId, const Value& value) {
    const Layer* layer = findLayer(effect(), layerId);
    if (!layer) {
        return makeError("That layer no longer exists.");
    }
    for (const SimpleControl& control : layer->controls) {
        if (control.id != controlId) {
            continue;
        }
        std::vector<CommandPtr> children;
        for (const ControlTarget& target : control.targets) {
            children.push_back(std::make_unique<SetPropertyCommand>(
                Path::property(layerId, target.module, target.property), value));
        }
        if (children.empty()) {
            return makeError("This control is not connected to anything.");
        }
        return state_->commands.push(
            std::make_unique<CompositeCommand>("Change " + control.label, std::move(children)));
    }
    // Any setting at all can be changed by the ID worked out from where it
    // lives: that is what the Advanced view and the implied controls use.
    for (const char* key : {"start", "duration"}) {
        if (impliedId(layerId, key) == controlId) {
            std::vector<CommandPtr> children;
            children.push_back(std::make_unique<SetPropertyCommand>(Path::layerField(layerId, key), value));
            return state_->commands.push(std::make_unique<CompositeCommand>(
                std::string_view(key) == "start" ? "Change Starts At" : "Change Length", std::move(children)));
        }
    }
    for (const Module& module : layer->modules) {
        if (!module.known()) {
            continue;
        }
        for (const PropertyDesc& desc : module.desc->properties) {
            if (impliedId(module.id, desc.key) != controlId) {
                continue;
            }
            std::vector<CommandPtr> children;
            children.push_back(
                std::make_unique<SetPropertyCommand>(Path::property(layerId, module.id, desc.key), value));
            return state_->commands.push(
                std::make_unique<CompositeCommand>("Change " + desc.label, std::move(children)));
        }
    }
    return makeError("That control no longer exists.");
}

PlaybackClock& Session::clock() { return state_->clock; }
const PlaybackClock& Session::clock() const { return state_->clock; }

void Session::tick(double realSeconds) {
    State& s = *state_;
    const Effect& e = s.document.effect();
    s.clock.configure(e.duration, e.loop == "loop", e.frameRate);
    s.clock.advance(realSeconds);

    std::shared_ptr<const Program> program = s.live.current();
    if (program.get() != &s.simulation.program()) {
        s.simulation.setProgram(std::move(program));
    }

    const std::int64_t target = s.clock.simulationStep();
    const std::int64_t behind = target - s.simulation.step();
    if (behind > 0 && behind <= kMaxStepsPerTick) {
        for (std::int64_t i = 0; i < behind; ++i) {
            s.simulation.advance();
        }
    } else if (behind != 0) {
        s.simulation.seek(target);
    }
    s.simulation.extract(s.frame);
    syncImages();
}

const RenderFrame& Session::frame() const { return state_->frame; }

std::uint32_t Session::particleCount() const { return state_->simulation.aliveCount(); }

std::vector<Id> Session::cappedLayers() const {
    std::vector<Id> out;
    for (const auto& emitter : state_->simulation.program().emitters) {
        if (emitter->capped()) {
            out.push_back(emitter->layer);
        }
    }
    return out;
}

// -------------------------------------------------------------- helpers

double linearToSrgb(double linear) {
    if (!(linear > 0.0)) {
        return 0.0;
    }
    if (linear <= 0.0031308) {
        return linear * 12.92;
    }
    return 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
}

double srgbToLinear(double srgb) {
    if (!(srgb > 0.0)) {
        return 0.0;
    }
    if (srgb <= 0.04045) {
        return srgb / 12.92;
    }
    return std::pow((srgb + 0.055) / 1.055, 2.4);
}

Heading headingFromDirection(const Vec3& d) {
    Heading out;
    const double flat = std::sqrt(d.x * d.x + d.y * d.y);
    const double length = std::sqrt(flat * flat + d.z * d.z);
    if (!(length > 1e-12)) {
        return out;  // no direction at all: call it "up"
    }
    if (flat > 1e-12) {
        out.heading = std::atan2(d.y, d.x) * 180.0 / kPi;
        if (out.heading < 0.0) {
            out.heading += 360.0;
        }
    }
    out.tilt = std::atan2(d.z, flat) * 180.0 / kPi;
    return out;
}

Vec3 directionFromHeading(const Heading& h) {
    const double heading = h.heading * kPi / 180.0;
    const double tilt = std::clamp(h.tilt, -90.0, 90.0) * kPi / 180.0;
    auto tidy = [](double v) { return std::abs(v) < 1e-12 ? 0.0 : v; };
    return Vec3{tidy(std::cos(heading) * std::cos(tilt)), tidy(std::sin(heading) * std::cos(tilt)),
                tidy(std::sin(tilt))};
}

}  // namespace vfx::editor

// ------------------------------------------------ changing the whole effect

namespace vfx::editor {

namespace {

// Lower-case letters, digits and dashes from a file name, and its extension.
std::string referencePath(std::string_view originalName, std::string_view bytes) {
    std::string stem, extension;
    const std::size_t dot = originalName.find_last_of('.');
    const std::string_view base = dot == std::string_view::npos ? originalName : originalName.substr(0, dot);
    if (dot != std::string_view::npos) {
        for (char c : originalName.substr(dot)) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.') {
                extension.push_back(c);
            } else if (c >= 'A' && c <= 'Z') {
                extension.push_back(static_cast<char>(c - 'A' + 'a'));
            }
        }
    }
    for (char c : base) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            stem.push_back(c);
        } else if (c >= 'A' && c <= 'Z') {
            stem.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (!stem.empty() && stem.back() != '-') {
            stem.push_back('-');
        }
    }
    while (!stem.empty() && stem.back() == '-') {
        stem.pop_back();
    }
    if (stem.empty()) {
        stem = "reference";
    }
    if (stem.size() > 40) {
        stem.resize(40);
    }
    char mark[16];
    std::snprintf(mark, sizeof mark, "-%08x", static_cast<unsigned>(crc32(bytes)));
    return std::string("reference/") + stem + mark + (extension.size() > 1 && extension.size() <= 6 ? extension : std::string());
}

bool usesAsset(const Layer& layer, Id asset) {
    for (const Module& m : layer.modules) {
        for (const Value& v : m.values) {
            if (const auto* ref = std::get_if<AssetRef>(&v); ref && ref->id == asset) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

Status Session::applyEffect(const Effect& next, std::string stepName, const std::vector<PictureUse>* pictures) {
    // The pictures first: a layer must never point at a file that is not there.
    if (pictures && !pictures->empty()) {
        ensureScratch();
        for (const PictureUse& use : *pictures) {
            const std::filesystem::path target = projectFolder() / pathFromUtf8(use.path);
            std::error_code ec;
            if (std::filesystem::exists(target, ec)) {
                continue;
            }
            std::filesystem::create_directories(target.parent_path(), ec);
            if (Status written = writeFileAtomic(target, use.png); !written) {
                return makeError("A picture for the rebuilt effect could not be saved.", written.error().message);
            }
        }
    }

    std::vector<CommandPtr> steps;
    for (const Layer& layer : effect().layers) {
        steps.push_back(std::make_unique<RemoveLayerCommand>(layer.id));
    }
    // An asset the effect already has (the same file) is used again.
    std::map<std::uint64_t, Id> same;
    std::vector<Asset> added;
    for (const Asset& asset : next.assets) {
        if (findAsset(effect(), asset.id)) {
            continue;
        }
        Id existing;
        for (const Asset& a : effect().assets) {
            if (a.path == asset.path && a.kind == asset.kind) {
                existing = a.id;
            }
        }
        if (existing.valid()) {
            same[asset.id.value] = existing;
        } else {
            added.push_back(asset);
        }
    }
    std::vector<Layer> layers = next.layers;
    for (Layer& layer : layers) {
        for (Module& m : layer.modules) {
            for (Value& v : m.values) {
                if (auto* ref = std::get_if<AssetRef>(&v)) {
                    if (const auto it = same.find(ref->id.value); it != same.end()) {
                        ref->id = it->second;
                    }
                }
            }
        }
    }
    // Cut-outs from an earlier rebuild that nothing draws any more are
    // dropped from the list. (Their files stay.)
    for (const Asset& asset : effect().assets) {
        if (asset.kind != "texture" || asset.path.rfind(std::string(kImagesFolder) + "/reference-", 0) != 0) {
            continue;
        }
        bool used = false;
        for (const Layer& layer : layers) {
            used = used || usesAsset(layer, asset.id);
        }
        if (!used) {
            steps.push_back(std::make_unique<RemoveAssetCommand>(asset.id));
        }
    }
    for (const Asset& asset : added) {
        steps.push_back(std::make_unique<AddAssetCommand>(asset));
    }
    for (Layer& layer : layers) {
        steps.push_back(std::make_unique<AddLayerCommand>(std::move(layer)));
    }
    if (next.duration != effect().duration) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("duration"), Value(next.duration)));
    }
    if (next.loop != effect().loop) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("loop"), Value(next.loop)));
    }
    if (next.frameRate != effect().frameRate) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("frameRate"), Value(next.frameRate)));
    }
    if (next.motionBlur != effect().motionBlur) {
        steps.push_back(std::make_unique<SetPropertyCommand>(Path::effect("motionBlur"), Value(next.motionBlur)));
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>(std::move(stepName), std::move(steps)));
    if (pushed) {
        images_.retryFailed();
    }
    return pushed;
}

Status Session::moveLayer(Id layer, int newIndex) {
    return state_->commands.push(std::make_unique<MoveLayerCommand>(layer, newIndex));
}

namespace {

// A layer like this one with ids of its own (its modules and controls too),
// unlocked. The name and group are left as they were.
Layer copyOfLayer(Document& doc, const Layer& source) {
    Layer copy = source;
    copy.id = doc.newId();
    copy.locked = false;
    std::map<std::uint64_t, Id> renamed;
    for (Module& m : copy.modules) {
        const Id fresh = doc.newId();
        renamed[m.id.value] = fresh;
        m.id = fresh;
    }
    for (SimpleControl& control : copy.controls) {
        control.id = doc.newId();
        for (ControlTarget& target : control.targets) {
            if (const auto it = renamed.find(target.module.value); it != renamed.end()) {
                target.module = it->second;
            }
        }
    }
    return copy;
}

}  // namespace

Status Session::duplicateLayers(const std::vector<Id>& layers, std::vector<Id>* created) {
    std::vector<const Layer*> sources;
    int last = -1;
    for (std::size_t i = 0; i < effect().layers.size(); ++i) {  // in the effect's order
        const Layer& l = effect().layers[i];
        if (std::find(layers.begin(), layers.end(), l.id) != layers.end()) {
            sources.push_back(&l);
            last = static_cast<int>(i);
        }
    }
    if (sources.empty()) {
        return makeError("Select the layers to copy first.");
    }
    Document& doc = state_->document;
    std::vector<CommandPtr> steps;
    std::vector<Id> ids;
    int at = last + 1;
    for (const Layer* source : sources) {
        Layer copy = copyOfLayer(doc, *source);
        copy.name = source->name + " copy";
        ids.push_back(copy.id);
        steps.push_back(std::make_unique<AddLayerCommand>(std::move(copy), at++));
    }
    const std::string name = sources.size() == 1 ? "Copy " + sources.front()->name
                                                 : "Copy " + std::to_string(sources.size()) + " layers";
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>(name, std::move(steps)));
    if (pushed && created) {
        *created = std::move(ids);
    }
    return pushed;
}

Status Session::duplicateGroup(std::string_view group, std::string* made) {
    std::vector<const Layer*> sources;
    int last = -1;
    for (std::size_t i = 0; i < effect().layers.size(); ++i) {
        const Layer& l = effect().layers[i];
        if (inGroup(l, group)) {
            sources.push_back(&l);
            last = static_cast<int>(i);
        }
    }
    if (sources.empty()) {
        return makeError("There is no group called that to copy.");
    }
    // Beside the original, in the same parent, under a name nothing has.
    const std::string parent = parentGroup(group);
    const std::string base = cleanGroupName(groupName(group) + " copy");
    const std::vector<std::string> existing = groups();
    std::string path;
    for (int n = 1;; ++n) {
        const std::string leaf = n == 1 ? base : base + " " + std::to_string(n);
        path = parent.empty() ? leaf : parent + "/" + leaf;
        if (std::find(existing.begin(), existing.end(), path) == existing.end()) {
            break;
        }
    }
    Document& doc = state_->document;
    std::vector<CommandPtr> steps;
    int at = last + 1;
    for (const Layer* source : sources) {
        Layer copy = copyOfLayer(doc, *source);
        // Groups inside the original are inside the copy, the same way.
        copy.group = path + source->group.substr(group.size());
        steps.push_back(std::make_unique<AddLayerCommand>(std::move(copy), at++));
    }
    Status pushed = state_->commands.push(std::make_unique<CompositeCommand>(groupStep("Copy", groupName(group)), std::move(steps)));
    if (pushed && made) {
        *made = path;
    }
    return pushed;
}

Status Session::duplicateLayer(Id layerId, Id* created) {
    const Layer* source = findLayer(effect(), layerId);
    if (!source) {
        return makeError("That layer is no longer there.");
    }
    Document& doc = state_->document;
    Layer copy = copyOfLayer(doc, *source);
    copy.name = source->name + " copy";
    const Id id = copy.id;
    const int index = layerIndex(effect(), layerId);
    Status pushed = state_->commands.push(std::make_unique<AddLayerCommand>(std::move(copy), index + 1));
    if (pushed && created) {
        *created = id;
    }
    return pushed;
}

Status Session::keepReference(std::string_view originalName, std::string_view bytes, std::string_view notesJson) {
    if (bytes.empty()) {
        return makeError("The reference file is empty.");
    }
    ensureScratch();
    const std::string relative = referencePath(originalName, bytes);
    const std::filesystem::path target = projectFolder() / pathFromUtf8(relative);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (Status written = writeFileAtomic(target, bytes); !written) {
            return makeError("The reference could not be copied next to the effect.", written.error().message);
        }
    }
    std::vector<CommandPtr> steps;
    for (const Asset& a : effect().assets) {
        if (a.kind == "reference") {
            steps.push_back(std::make_unique<RemoveAssetCommand>(a.id));
        }
    }
    Asset asset;
    asset.id = state_->document.newId();
    asset.kind = "reference";
    asset.path = relative;
    if (!notesJson.empty()) {
        asset.extra.emplace_back("notes", std::string(notesJson));
    }
    steps.push_back(std::make_unique<AddAssetCommand>(std::move(asset)));
    return state_->commands.push(std::make_unique<CompositeCommand>("Keep reference", std::move(steps)));
}

Status Session::setReferenceNotes(std::string_view notesJson) {
    for (const Asset& a : effect().assets) {
        if (a.kind != "reference") {
            continue;
        }
        Asset changed = a;
        changed.extra.clear();
        for (const auto& entry : a.extra) {
            if (entry.first != "notes") {
                changed.extra.push_back(entry);
            }
        }
        if (!notesJson.empty()) {
            changed.extra.emplace_back("notes", std::string(notesJson));
        }
        std::vector<CommandPtr> steps;
        steps.push_back(std::make_unique<RemoveAssetCommand>(a.id));
        steps.push_back(std::make_unique<AddAssetCommand>(std::move(changed)));
        return state_->commands.push(std::make_unique<CompositeCommand>("Reference settings", std::move(steps)));
    }
    return makeError("This effect has no reference kept with it.");
}

Session::KeptReference Session::keptReference() const {
    KeptReference kept;
    for (const Asset& a : effect().assets) {
        if (a.kind != "reference") {
            continue;
        }
        kept.found = true;
        kept.file = projectFolder() / pathFromUtf8(a.path);
        kept.name = pathToUtf8(kept.file.filename());
        for (const auto& entry : a.extra) {
            if (entry.first == "notes") {
                kept.notes = entry.second;
            }
        }
    }
    return kept;
}

}  // namespace vfx::editor

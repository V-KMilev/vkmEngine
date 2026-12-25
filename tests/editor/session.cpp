// The scene's files: open, save, paste, and the reload of a new build of the module and of changed shaders.

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/clipboard_actions.h"
#include "actions/component_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "core/clock.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "core/player_settings.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/editor_cook.h"
#include "session/asset/file_import.h"
#include "session/project/project_controller.h"
#include "session/project/reload_watcher.h"
#include "session/world_changes.h"
#include "system/script/behaviors.h"
#include "system/script/module/script_module.h"

#include "editor/desk.h"
#include "fixture/fixture.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

namespace fs = std::filesystem;

constexpr ProjectController::OpenKind Requested = ProjectController::OpenKind::Requested;

int countEntities(const Scene& scene) {
    int count = 0;
    scene.forEachEntity([&](EntityId) { ++count; });
    return count;
}

// A look at the shaders lasts until letGo(), and each finds two to reload.
class HeldShaders : public NoPreviews {
    public:
        static constexpr uint32_t FOUND = 2;

    public:
        HeldShaders() = default;
        ~HeldShaders() override = default;

        HeldShaders(const HeldShaders& other) = delete;
        HeldShaders& operator=(const HeldShaders& other) = delete;

        HeldShaders(HeldShaders && other) = delete;
        HeldShaders& operator=(HeldShaders && other) = delete;

    public:
        std::function<uint32_t()> lookAtShaders() override {
            ++m_looks;
            m_free.wait();
            return [this] {
                m_reloadedOn = std::this_thread::get_id();
                return FOUND;
            };
        }

        void letGo() { m_let.set_value(); }

        int looks() const { return m_looks; }
        std::thread::id reloadedOn() const { return m_reloadedOn; }

    private:
        std::promise<void>       m_let;
        std::shared_future<void> m_free = m_let.get_future().share();
        std::atomic<int>         m_looks{0};
        std::thread::id          m_reloadedOn;
};

std::string sceneFile(const fs::path& root, const char* name, int cubes) {
    Bench maker;
    Desk& desk = maker.desk;
    for (int i = 0; i < cubes; ++i) createEntity(desk.ec, EntityKind::Cube);
    const std::string file = (root / Roots::Folder::scenes / name).string();
    REQUIRE(SceneSerializer::save(desk.scene(), desk.resources(), file));
    return file;
}

bool doneAtFrameStart(Desk& desk, ScriptModule& module, const std::function<bool()>& done) {
    FrameContext& at = desk.ec.frame;
    desk.state.shell.changes.resolve(desk.ec, module);
    if (done()) return true;
    beginWork(at);
    at.sceneChange.update(at);
    return false;
}

fs::path projectOf(const char* name, int cubes) {
    fs::path root = openProject(name);
    sceneFile(root, "level.json", cubes);
    writeText(
        root / Project::FILE,
        R"({"name": ")" + std::string(name) + R"(", "entryScene": "scenes/level.json"})"
    );
    return root;
}

} // namespace

TEST("a scene that will not load leaves the open one as it was: its world, its path and its history") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere);
    desk.state.document.selection.select(added);

    writeText(root / Roots::Folder::scenes / "broken.json", "{ \"version\": ");
    writeText(root / Roots::Folder::scenes / "future.json", "{ \"version\": 999, \"entities\": [] }");
    for (const char* bad : {"broken.json", "future.json", "missing.json"}) {
        const std::string file = (root / Roots::Folder::scenes / bad).string();
        desk.open(file);
        CHECK(desk.said("Load failed: " + file));
        CHECK(desk.state.document.path == level);
        CHECK(desk.scene().isAlive(added));
        CHECK(countEntities(desk.scene()) == 2);
        CHECK(desk.state.document.commands.undoDepth() == 1);
        CHECK(desk.state.document.selection.active() == added);
        CHECK(desk.state.document.commands.isDirty());
    }
}

TEST("a scene opened under the loading screen is read off the frame and built once the frame shown is the cover, the old world standing until it arrives") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere);
    REQUIRE(desk.state.document.commands.canUndo());

    // The cover is up from the request, though the frame shown is still of the old world.
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    desk.session.loadPath(desk.ec.frame, desk.state, other);
    CHECK(desk.ec.frame.sceneChange.covered());
    const uint64_t old = desk.scene().epoch();
    const auto standing = [&] {
        return desk.scene().epoch() == old && desk.state.document.path == level && desk.scene().isAlive(added)
            && desk.state.document.commands.canUndo();
    };
    CHECK(standing());

    // However soon the read is done, the new world waits for the frames that show the cover.
    for (uint32_t frame = 0; frame < SceneChange::COVERED_FRAMES; ++frame) {
        beginWork(desk.ec.frame);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(standing());

    bool stood = true;
    FrameContext& at = desk.ec.frame;
    const auto replaced = [&] {
        stood = stood && standing();
        beginWork(at);
        at.sceneChange.update(at);
        return desk.scene().epoch() != old;
    };
    WAIT_FOR(replaced());
    desk.ec.frame.loading = nullptr;

    CHECK(stood);
    CHECK(desk.state.document.path == other);
    CHECK(countEntities(desk.scene()) == 3);
    CHECK(!desk.state.document.commands.canUndo());
    CHECK(desk.state.project.recentScenes.front() == other);
}

TEST("an open given up for another is said to have failed by nobody, and the other is the one that arrives") {
    const fs::path root = openProject();
    const std::string first  = sceneFile(root, "first.json", 1);
    const std::string second = sceneFile(root, "second.json", 2);
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    for (const bool running : {false, true}) {
        desk.session.loadPath(desk.ec.frame, desk.state, first);
        if (running) desk.ec.frame.sceneChange.update(desk.ec.frame);
        desk.session.loadPath(desk.ec.frame, desk.state, second);
        WAIT_FOR(doneAtFrameStart(desk, module, [&] { return !desk.ec.frame.sceneChange.replacing(); }));
        CHECK(desk.state.document.path == second);
        CHECK(countEntities(desk.scene()) == 2);
        CHECK(!desk.said("Load failed: " + first));
    }
    desk.ec.frame.loading = nullptr;
}

TEST("an open is a clean break: history, selection, eye and lock go, and an import no scene names stays behind") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere);
    desk.state.document.selection.select(added);
    desk.state.document.hiddenInView.push_back(added);
    desk.state.document.lockedInView.push_back(added);
    // A sound that was imported and given to nothing yet.
    const fs::path sound = scratch() / "downloads" / "fire.wav";
    writeWav(sound, 48000, 1, std::vector<int16_t>(48000, 1000));
    FileImport::importFiles({sound.string()}, desk.state);
    desk.runCook();
    REQUIRE(desk.resources().findByName<AudioClipAsset>("assets/audio/fire.wav"));

    desk.open(other);
    CHECK(desk.state.document.path == other);
    CHECK(countEntities(desk.scene()) == 3);
    CHECK(!desk.state.document.commands.canUndo());
    CHECK(desk.state.document.selection.entities().empty());
    CHECK(desk.state.document.hiddenInView.empty());
    CHECK(desk.state.document.lockedInView.empty());
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(!desk.resources().findByName<AudioClipAsset>("assets/audio/fire.wav"));
    CHECK(desk.state.project.recentScenes.front() == other);
}

TEST("a copy pastes under its parent in its own scene, and in another at the root where it stood") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 0);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk   = bench.desk;
    Scene& scene = desk.scene();
    desk.open(level);
    const EntityId holder = createEntity(desk.ec, EntityKind::Empty);
    scene.get<Transform>(holder).position = {10.0f, 0.0f, 0.0f};
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, holder);
    const auto worldAt  = [&](EntityId id) { return glm::vec3(
        HierarchyOperations::computeWorldMatrix(scene, id)[3]
    ); };

    desk.state.document.selection.select(cube);
    copySelection(desk.ec);
    paste(desk.ec);
    const EntityId here = desk.state.document.selection.active();
    REQUIRE(here);
    CHECK(here != cube);
    CHECK(scene.get<Hierarchy>(here).parent() == holder);
    CHECK_NEAR(worldAt(here), glm::vec3(10.0f, 0.0f, 0.0f), 1e-5f);

    // The entities of another scene hold the slots that the copy's parent had, and none of them is that parent.
    desk.open(other);
    paste(desk.ec);
    const EntityId there = desk.state.document.selection.active();
    REQUIRE(there);
    const Hierarchy* link = scene.tryGet<Hierarchy>(there);
    CHECK(!(link && link->parent()));
    CHECK_NEAR(worldAt(there), glm::vec3(10.0f, 0.0f, 0.0f), 1e-5f);
    CHECK(desk.resources().isAlive(scene.get<Mesh>(there).mesh));
    CHECK(desk.state.document.commands.undoDepth() == 1);
}

TEST("what would throw a dirty scene away asks first: Save writes it before going on, Cancel keeps it") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    desk.open(level);
    createEntity(desk.ec, EntityKind::Sphere);
    const std::string saved = readText(level);
    Pointer pointer;
    const auto frame = [&] {
        desk.state.shell.changes.resolve(desk.ec, module);
        pointer.frame([&] { desk.drawDialogs(); });
        // The end of the frame, where an open arrives.
        desk.ec.frame.sceneChange.update(desk.ec.frame);
    };

    // Nothing happens until the prompt is answered, and a second change waits behind the first.
    desk.state.shell.changes.request(WorldChange::Open, other);
    desk.state.shell.changes.request(WorldChange::New);
    frame();
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::Open);
    CHECK(desk.state.document.path == level);
    CHECK(countEntities(desk.scene()) == 2);

    // A Cancel drops only the change that was asked about, and then the next one is asked about.
    const auto cancels = [&] {
        pointer.key(ImGuiKey_Escape, true);
        frame();
        pointer.key(ImGuiKey_Escape, false);
        frame();
        frame();
        return desk.state.shell.changes.pending();
    };
    CHECK(cancels() == WorldChange::New);
    CHECK(cancels() == WorldChange::None);
    CHECK(desk.state.document.path == level);
    CHECK(countEntities(desk.scene()) == 2);
    CHECK(holds(level, saved));

    desk.state.shell.changes.request(WorldChange::Open, other);
    frame();
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();
    CHECK(desk.state.document.path == other);
    CHECK(countEntities(desk.scene()) == 3);
    Scene written;
    ResourceManager writtenAssets;
    REQUIRE(SceneSerializer::load(written, writtenAssets, level));
    CHECK(countEntities(written) == 2);

    desk.state.shell.changes.request(WorldChange::New);
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    CHECK(desk.state.document.path.empty());
}

TEST("a Save the prompt answers for an untitled scene waits for its name, and backing out drops the request") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    createEntity(desk.ec, EntityKind::Cube);
    Pointer pointer;
    const auto frame = [&](ImGuiKey key) {
        desk.state.shell.changes.resolve(desk.ec, module);
        if (key != ImGuiKey_None) pointer.key(key, true);
        pointer.frame([&] { desk.drawDialogs(); });
        if (key != ImGuiKey_None) pointer.key(key, false);
    };

    desk.state.shell.changes.request(WorldChange::New);
    frame(ImGuiKey_None);
    frame(ImGuiKey_Enter);
    // Save was chosen. The scene has no file, so Save As asks for one, and the New waits for it.
    frame(ImGuiKey_None);
    frame(ImGuiKey_None);
    CHECK(desk.state.shell.changes.pending() == WorldChange::New);
    CHECK(countEntities(desk.scene()) == 1);

    frame(ImGuiKey_Escape);
    frame(ImGuiKey_None);
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    CHECK(countEntities(desk.scene()) == 1);
    CHECK(desk.state.document.commands.isDirty());
}

TEST("Save As names the scene's file, and the first scene saved is where the game starts") {
    const fs::path root = openProject();
    writeText(root / Project::FILE, "{ \"name\": \"Test\" }");
    Bench bench;
    Desk& desk = bench.desk;
    createEntity(desk.ec, EntityKind::Cube);
    REQUIRE(desk.state.document.path.empty());

    desk.session.save(desk.ec.frame, desk.state);
    Pointer pointer;
    const auto frame = [&] { pointer.frame([&] { desk.drawDialogs(); }); };
    frame();
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();

    const std::string file = (root / Roots::Folder::scenes / "scene.json").string();
    CHECK(desk.state.document.path == file);
    CHECK(!desk.state.document.commands.isDirty());
    Scene written;
    ResourceManager writtenAssets;
    REQUIRE(SceneSerializer::load(written, writtenAssets, file));
    CHECK(countEntities(written) == 1);
    CHECK(desk.ec.frame.project.entryScene == "scenes/scene.json");
    CHECK(parseJson(
        readText(root / Project::FILE)
    ).value("entryScene", "") == "scenes/scene.json");
    CHECK(desk.said("The game now starts in scenes/scene.json"));
}

TEST("a new build of the module, seen by its stamp, is reloaded, and a stamp already there at the open is no build") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    createEntity(desk.ec, EntityKind::Cube);
    ScriptModule module;
    REQUIRE(module.load(Roots::gameplayModule(), &desk.ec.frame.events) == ModuleLoad::Missing);
    const fs::path stamp = ReloadWatcher::stampOf(Roots::gameplayModule());
    writeText(stamp, "");
    const fs::file_time_type built = fs::last_write_time(stamp);
    ReloadWatcher watcher(module);

    // There is no module to load here, so every reload that runs says so in the log.
    const auto reloads = [&] {
        const int tried = countInLog("the module still does not load");
        watcher.update(desk.ec);
        desk.state.shell.changes.resolve(desk.ec, module);
        return countInLog("the module still does not load") != tried;
    };
    CHECK(!reloads());
    CHECK(!reloads());
    CHECK(desk.sayings().empty());

    fs::last_write_time(stamp, built + std::chrono::seconds(10));
    CHECK(reloads());
    CHECK(desk.said("Script reload failed"));
    CHECK(!reloads());

    // A stamp that is deleted and comes back counts as a build too.
    fs::remove(stamp);
    CHECK(!reloads());
    writeText(stamp, "");
    CHECK(reloads());
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    CHECK(reloads());
    CHECK(countEntities(desk.scene()) == 1);
}

TEST("no frame waits for the look at the shaders, one look runs at a time, and the frame that takes it reloads them") {
    HeldShaders shaders;
    openProject();
    Bench bench;
    Desk& desk   = bench.desk;
    Clock& clock = desk.ec.frame.clock;
    clock.setPaused(true);
    clock.beginFrame();
    EditorCoreContext ec{
        desk.ec.frame,
        desk.state,
        desk.ec.cameraController,
        shaders,
        desk.ec.audioSystem,
        desk.session,
        desk.play
    };
    const ScriptModule module;
    ReloadWatcher watcher(module);
    const auto frameUntilLook = [&] {
        clock.requestStep(static_cast<int>(std::ceil(EditorCook::LOOK_INTERVAL / clock.fixedStep())));
        clock.beginFrame();
        while (clock.consumeFixedStep()) {}
        watcher.update(ec);
    };

    frameUntilLook();
    WAIT_FOR(shaders.looks() == 1);
    frameUntilLook();
    CHECK(desk.sayings().empty());
    shaders.letGo();
    desk.runCook();
    CHECK(shaders.looks() == 1);
    CHECK(shaders.reloadedOn() == std::this_thread::get_id());
    CHECK(desk.said("Reloaded " + std::to_string(HeldShaders::FOUND) + " shader(s)"));

    frameUntilLook();
    desk.runCook();
    CHECK(shaders.looks() == 2);
}

TEST("the Hierarchy's eye and lock hold over Stop and over a script reload") {
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    // These slots were used before, so each id is past its slot's first generation.
    const EntityId first  = scene.createEntity();
    const EntityId second = scene.createEntity();
    scene.destroyEntity(first);
    scene.destroyEntity(second);
    const EntityId hidden = createEntity(desk.ec, EntityKind::Cube);
    const EntityId locked = createEntity(desk.ec, EntityKind::Sphere);
    desk.state.document.hiddenInView = {hidden};
    desk.state.document.lockedInView = {locked};
    ScriptModule module;

    // Each list names its entity in the world that came back, under the id it had.
    const auto names = [&](const std::vector<EntityId>& list, EntityId was) {
        return list.size() == 1 && scene.isAlive(list[0]) && list[0] == was;
    };
    desk.startPlay();
    desk.stop();
    CHECK(names(desk.state.document.hiddenInView, hidden));
    CHECK(names(desk.state.document.lockedInView, locked));
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    desk.state.shell.changes.resolve(desk.ec, module);
    CHECK(names(desk.state.document.hiddenInView, hidden));
    CHECK(names(desk.state.document.lockedInView, locked));
}

TEST("a script reload in Edit mode takes each behavior through its fields in place, and leaves the world nothing of the old module") {
    // Destroyed after the world, because what the world holds of the module must go before the module does.
    ScriptModule module;
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    REQUIRE(module.load(installModule("game_v1"), &desk.ec.frame.events) == ModuleLoad::Loaded);

    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    ScriptComponent script;
    ComponentSerializer::load(parseJson(R"({"behaviors": [
        {"type": "Counter", "properties": {"speed": 3.0, "label": "crate"}}]})"), script, desk.resources());
    REQUIRE(script.behaviors.size() == 1);
    scene.add(crate, std::move(script));
    const std::vector<EntityId> before = entityIds(scene);
    const size_t depth = desk.state.document.commands.undoDepth();
    const uint64_t epoch = scene.epoch();

    installModule("game_v2");
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    desk.state.shell.changes.resolve(desk.ec, module);
    REQUIRE(desk.said("Reloaded code"));

    CHECK(entityIds(scene) == before);
    CHECK(scene.epoch() == epoch);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    const ScriptComponent& reloaded = scene.get<ScriptComponent>(crate);
    nlohmann::json written = ComponentSerializer::save(reloaded, desk.resources());
    const nlohmann::json& counter = written["behaviors"][0];
    CHECK(counter["type"] == "Counter");
    CHECK(counter["properties"]["speed"] == 3.0f);
    CHECK(counter["properties"]["label"] == "crate");

    // These call no code of the unloaded module.
    Scene copy;
    copy.copyFrom(scene);
    desk.startPlay();
    desk.stop();
    deleteEntity(scene, desk.state, crate);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(scene.has<ScriptComponent>(crate));
    copy.clear();
}

TEST("a deleted entity undone after a script reload in Edit mode is named again by what held it") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId door  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId frame = createEntity(desk.ec, EntityKind::Cube);
    Joint hinge;
    hinge.connected = door;
    addComponent(desk.ec, {frame}, hinge, "Joint", "Add Joint");
    deleteEntity(scene, desk.state, door);
    desk.state.document.commands.endGesture();
    ScriptModule module;

    desk.state.shell.changes.request(WorldChange::ReloadCode);
    desk.state.shell.changes.resolve(desk.ec, module);
    undo(desk.ec);
    CHECK(scene.isAlive(door));
    CHECK(scene.get<Joint>(frame).connected == door);
}

TEST("the eye and lock let go at Stop of an entity play made, whose id the next one may take") {
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    // Play creates an entity in the free slot, and after Stop the slot gives out the same id again.
    scene.destroyEntity(scene.createEntity());
    desk.startPlay();
    const EntityId made = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.hiddenInView = {made};
    desk.state.document.lockedInView = {made};
    desk.stop();

    REQUIRE(createEntity(desk.ec, EntityKind::Cube) == made);
    CHECK(desk.state.document.hiddenInView.empty());
    CHECK(desk.state.document.lockedInView.empty());
}

TEST("a pasted entity refers to what its original refers to, in its own scene and after Stop, and to none of it once that is gone or in another scene") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 0);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk   = bench.desk;
    Scene& scene = desk.scene();
    desk.open(level);
    const EntityId post = createEntity(desk.ec, EntityKind::Cube);
    const EntityId gate = createEntity(desk.ec, EntityKind::Cube, post);
    scene.add(gate, Joint{}).connected = post;
    desk.state.document.selection.select(gate);
    copySelection(desk.ec);
    const auto pastedTo = [&] {
        paste(desk.ec);
        return scene.get<Joint>(desk.state.document.selection.active()).connected;
    };

    CHECK(pastedTo() == post);
    desk.startPlay();
    desk.stop();
    CHECK(pastedTo() == post);
    scene.destroyEntity(post);
    CHECK(!pastedTo());
    // The entities of another scene hold the slot that the post had.
    desk.open(other);
    CHECK(!pastedTo());
}

TEST("a copy taken in play under an entity play made pastes at the top level after Stop") {
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    // Play creates an entity in the free slot, and after Stop the slot gives out the same id again.
    scene.destroyEntity(scene.createEntity());
    desk.startPlay();
    const EntityId holder = createEntity(desk.ec, EntityKind::Cube);
    const EntityId held   = createEntity(desk.ec, EntityKind::Sphere);
    HierarchyOperations::setParent(scene, held, holder);
    desk.state.document.selection.select(held);
    copySelection(desk.ec);
    desk.stop();

    REQUIRE(createEntity(desk.ec, EntityKind::Cube) == holder);
    paste(desk.ec);
    const EntityId pasted = desk.state.document.selection.active();
    REQUIRE(scene.isAlive(pasted));
    const Hierarchy* node = scene.tryGet<Hierarchy>(pasted);
    const bool atRoot     = !node || !node->parent();
    CHECK(atRoot);
}

TEST("a scene asked in a play session is opened over the authored world, Stop first: one that will not load leaves that world in Edit mode") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    desk.startPlay();

    // The queue stops the session, then opens the scene.
    const std::string broken = (root / Roots::Folder::scenes / "broken.json").string();
    writeText(broken, "{ \"version\": ");
    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Open, broken);
    desk.state.shell.changes.resolve(desk.ec, module);
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    CHECK(desk.said("Load failed: " + broken));
    CHECK(!desk.play.isPlaying());
    CHECK(desk.state.document.path == level);
    CHECK(countEntities(desk.scene()) == 1);
}

TEST("a script reload in Edit mode keeps the tier Render Settings shows, as its panel still says it does") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    PlayerStore& player = desk.ec.frame.player;
    player.setQuality(GraphicsPreset::Low);

    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    desk.state.shell.changes.resolve(desk.ec, module);
    CHECK(player.settings().graphics.quality == GraphicsPreset::Low);
}

TEST("a project whose project.json does not read opens with its defaults, and says so") {
    const fs::path root = openProject();
    writeText(root / Project::FILE, "{ \"name\": ");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    CHECK(desk.said("project.json did not read"));
}

TEST("a project's first world opens as a game's, under the loading screen, its path taken as it arrives") {
    const fs::path root = openProject();
    Scene one;
    one.add(one.createEntity(), Transform{});
    const std::string entry = (root / Roots::Folder::scenes / "one.json").string();
    REQUIRE(SceneSerializer::save(one, ResourceManager{}, entry));
    writeText(root / Project::FILE, R"({"name": "one", "entryScene": "scenes/one.json"})");

    Bench bench;
    Desk& desk = bench.desk;
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), Requested));
    SceneChange& change = desk.ec.frame.sceneChange;
    CHECK(change.covered());
    uint32_t frames = 0;
    const auto loaded = [&] {
        CHECK(desk.state.document.path.empty());
        beginWork(desk.ec.frame);
        change.update(desk.ec.frame);
        ++frames;
        return desk.scene().entityCount() > 0u;
    };
    WAIT_FOR(loaded());
    desk.ec.frame.loading = nullptr;

    CHECK(desk.scene().entityCount() == 1u);
    CHECK(frames > SceneChange::COVERED_FRAMES);
    CHECK(desk.state.document.path == entry);
    CHECK(desk.state.project.recentScenes.front() == entry);
    CHECK(!desk.state.document.commands.isDirty());
}

TEST("a project asked for while another's first world is on its way in opens once that is in, with its own first world, and what was asked of the other goes") {
    // Both entry scenes have the same name, so one could be mistaken for the other.
    const fs::path two = projectOf("two", 3);
    const fs::path one = projectOf("one", 1);
    Bench bench;
    Desk& desk = bench.desk;
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, one.string(), Requested));
    REQUIRE(desk.ec.frame.sceneChange.replacing());

    // As when `vkm new` ends, which may be while a world is covered.
    desk.state.shell.changes.request(WorldChange::OpenProject, two.string());
    // And as when a build of the first project ends.
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    const std::string second = (two / Roots::Folder::scenes / "level.json").string();
    WAIT_FOR(doneAtFrameStart(desk, module, [&] { return desk.state.document.path == second; }));
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    desk.ec.frame.loading = nullptr;

    CHECK(countEntities(desk.scene()) == 3);
    CHECK(fs::equivalent(Roots::projectRoot(), two));
    // Neither scene failed to load, and the default scene did not stand in.
    CHECK(drainErrorReports().empty());
}

TEST("Stop while a world the game asked for is on its way in leaves the authored world standing, not the game's") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string next  = sceneFile(root, "next.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    desk.startPlay();
    SceneChange& change = desk.ec.frame.sceneChange;
    change.load(next, desk.scene().epoch());
    // Its read has begun. A load that was only asked for is dropped with the world that asked.
    change.update(desk.ec.frame);
    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Stop);
    WAIT_FOR(doneAtFrameStart(desk, module, [&] { return !desk.play.isPlaying() && !change.replacing(); }));
    desk.ec.frame.loading = nullptr;

    CHECK(desk.state.document.path == level);
    CHECK(countEntities(desk.scene()) == 1);
}

TEST("a code reload asked while a scene of the module's behaviors is being built for the game waits until that has come or failed, after a load that failed too") {
    const fs::path root = openProject();
    ScriptModule module;
    Bench bench;
    Desk& desk = bench.desk;
    REQUIRE(module.load(installModule("game_v1"), &desk.ec.frame.events) == ModuleLoad::Loaded);
    const fs::path scenes = root / Roots::Folder::scenes;
    const std::string counter = R"({"id": 1, "components": {"Script": {"behaviors": [{"type": "Counter", "properties": {}}]}}})";
    writeText(scenes / "next.json", R"({"version": 1, "entities": [)" + counter + "]}");
    writeText(scenes / "torn.json", R"({"version": 1, "entities": [)" + counter + R"(, {"id": 2, "components": {"Light": {"intensity": "bright"}}}]})");

    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    SceneChange&  change  = desk.ec.frame.sceneChange;
    WorldChanges& changes = desk.state.shell.changes;
    desk.startPlay();
    change.load("scenes/none.json", desk.scene().epoch());
    WAIT_FOR(doneAtFrameStart(desk, module, [&] { return !change.replacing(); }));
    for (const char* asked : {"scenes/torn.json", "scenes/next.json"}) {
        change.load(asked, desk.scene().epoch());
        changes.request(WorldChange::ReloadCode);
        bool waited = false;
        WAIT_FOR(doneAtFrameStart(desk, module, [&] {
            const bool waits = changes.pending() == WorldChange::ReloadCode;
            CHECK(waits == change.replacing());
            waited = waited || waits;
            return !waits;
        }));
        CHECK(waited);
    }
    CHECK(countInLog("failed to load; staying in the current one") == 2);
    CHECK(desk.said("Reloaded code"));
    desk.stop();
    desk.ec.frame.loading = nullptr;
}

TEST("a quit with nothing to write does not wait for the world on its way in, and one that saves first does") {
    const fs::path one = projectOf("one", 1);
    ScriptModule module;
    LoadingFrame cover;
    const auto quits = [&](bool saves) {
        Bench bench;
        Desk& desk = bench.desk;
        desk.ec.frame.loading = &cover;
        REQUIRE(ProjectController::open(desk.ec, module, one.string(), Requested));
        desk.state.shell.changes.request(WorldChange::Quit);
        if (saves) desk.state.shell.changes.save();
        desk.state.shell.changes.resolve(desk.ec, module);
        const bool quit = desk.ec.frame.ending;
        WAIT_FOR(doneAtFrameStart(desk, module, [&] { return desk.ec.frame.ending; }));
        desk.ec.frame.loading = nullptr;
        return quit;
    };
    CHECK(quits(false));
    CHECK(!quits(true));
}

TEST("a quit goes before a change that waits for a world on its way in, and canceled it gives that one its turn back") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string next  = sceneFile(root, "next.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    LoadingFrame cover;
    desk.ec.frame.loading = &cover;
    desk.startPlay();
    SceneChange& change = desk.ec.frame.sceneChange;
    change.load(next, desk.scene().epoch());
    change.update(desk.ec.frame);
    ScriptModule module;
    WorldChanges& changes = desk.state.shell.changes;
    changes.request(WorldChange::Stop);
    changes.resolve(desk.ec, module);
    REQUIRE(change.replacing());
    REQUIRE(changes.pending() == WorldChange::Stop);

    // The project's settings have changed, so Quit asks first.
    desk.ec.frame.project.tickRate = 50;
    changes.request(WorldChange::Quit);
    CHECK(changes.pending() == WorldChange::Quit);
    CHECK(changes.waitsOnPrompt(desk.state, desk.ec.frame.project));
    changes.cancel();
    CHECK(changes.pending() == WorldChange::Stop);

    changes.request(WorldChange::Quit);
    changes.discard();
    changes.resolve(desk.ec, module);
    CHECK(desk.ec.frame.ending);
    desk.ec.frame.loading = nullptr;
}

TEST("a quit while a world given up is being replaced asks nothing more of it, and asks again once that open has failed") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    const std::string gone  = (root / Roots::Folder::scenes / "gone.json").string();
    ScriptModule module;
    LoadingFrame cover;
    for (const std::string& target : {other, gone}) {
        Bench bench;
        Desk& desk = bench.desk;
        desk.open(level);
        createEntity(desk.ec, EntityKind::Sphere);
        FrameContext& at = desk.ec.frame;
        at.loading = &cover;
        WorldChanges& changes = desk.state.shell.changes;
        changes.request(WorldChange::Open, target);
        REQUIRE(changes.waitsOnPrompt(desk.state, at.project));
        changes.discard();
        changes.resolve(desk.ec, module);
        REQUIRE(at.sceneChange.replacing());
        REQUIRE(desk.state.document.commands.isDirty());
        if (target == gone) WAIT_FOR(doneAtFrameStart(desk, module, [&] { return !at.sceneChange.replacing(); }));

        changes.request(WorldChange::Quit);
        CHECK(changes.waitsOnPrompt(desk.state, at.project) == (target == gone));
        changes.resolve(desk.ec, module);
        CHECK(at.ending == (target == other));
        at.loading = nullptr;
    }
}

TEST("a quit asked while an open waits asks in its place, and the game that open had paused runs on through the prompt and after its Cancel") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    FrameContext& at = desk.ec.frame;
    desk.play.play(at, desk.state);
    WorldChanges& changes = desk.state.shell.changes;
    changes.request(WorldChange::Open, other);
    changes.pauseGameForChange(at, desk.state, desk.play);
    REQUIRE(at.clock.isPaused());

    at.project.tickRate = 50;
    changes.request(WorldChange::Quit);
    REQUIRE(changes.waitsOnPrompt(desk.state, at.project));
    changes.pauseGameForChange(at, desk.state, desk.play);
    CHECK(!at.clock.isPaused());
    changes.cancel();
    CHECK(changes.pending() == WorldChange::None);
    CHECK(desk.play.isPlaying());
}

TEST("Play waits from the frame a world is asked for, before the loading screen has covered the one standing") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    desk.open(level);
    FrameContext& at = desk.ec.frame;
    LoadingFrame cover;
    at.loading = &cover;
    // As a loading screen leaves it once the world is in place.
    at.sceneChange.setScreenCovers(false);
    desk.ec.opening = worldOpens(at, true);
    REQUIRE(canRun(desk.ec, EditorCommand::PlayStop));

    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Open, other);
    desk.state.shell.changes.resolve(desk.ec, module);
    desk.ec.opening = worldOpens(at, true);
    CHECK(!canRun(desk.ec, EditorCommand::PlayStop));
    at.loading = nullptr;
}

TEST("a project's cook goes with it: its job in hand ends in the project it was asked in, and those behind it are given up, said in the log, and never run in the next") {
    const fs::path two = projectOf("two", 3);
    const fs::path one = projectOf("one", 1);
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, one.string(), Requested));

    // This job is held until the one behind it is destroyed, which is when the closing project gives that one up.
    auto behind = std::make_shared<std::promise<void>>();
    std::promise<void> begun;
    fs::path workedIn;
    bool landed = false;
    bool ranOn  = false;
    desk.state.project.cook->post(
        "the job in hand",
        [&, givenUp = behind->get_future().share()]() -> EditorCook::Completion {
            begun.set_value();
            givenUp.wait();
            workedIn = AssetFolder::project().root();
            return [&landed](EditorCoreContext&) { landed = true; };
        }
    );
    begun.get_future().wait();
    desk.state.project.cook->post(
        "the job behind",
        [&ranOn, held = std::move(behind)]() -> EditorCook::Completion {
            ranOn = true;
            return {};
        }
    );

    REQUIRE(ProjectController::open(desk.ec, module, two.string(), Requested));
    desk.runCook();
    CHECK(fs::equivalent(workedIn, one));
    CHECK(!landed);
    CHECK(!ranOn);
    CHECK(countInLog("given up: the job behind") == 1);
}

TEST("an entry scene that will not load leaves the default scene with no path and says so, and none named opens it as New does") {
    const fs::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Broken", "entryScene": "scenes/gone.json"})");
    ScriptModule module;
    Bench failed;
    REQUIRE(ProjectController::open(failed.desk.ec, module, root.string(), Requested));
    // The entry scene fails at the end of the first frame. The default scene is asked for then, and comes at the end of the next.
    failed.desk.ec.frame.sceneChange.update(failed.desk.ec.frame);
    failed.desk.ec.frame.sceneChange.update(failed.desk.ec.frame);
    CHECK(failed.desk.scene().entityCount() > 0u);
    // The scene has no path, so a save asks for a name instead of writing over the file that failed.
    CHECK(failed.desk.state.document.path.empty());
    const std::vector<ErrorReport> said = drainErrorReports();
    REQUIRE(said.size() == 1u);
    CHECK(said[0].source.find("gone.json") != std::string::npos);

    writeText(root / Project::FILE, R"({"name": "Empty"})");
    Bench empty;
    REQUIRE(ProjectController::open(empty.desk.ec, module, root.string(), Requested));
    empty.desk.ec.frame.sceneChange.update(empty.desk.ec.frame);
    CHECK(empty.desk.scene().entityCount() == failed.desk.scene().entityCount());
    CHECK(empty.desk.state.document.path.empty());
}

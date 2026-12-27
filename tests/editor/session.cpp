// The scene's files: open, save, paste, and the reload of a new build of the module and of changed shaders.

#include <chrono>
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
#include "io/scene/entity_places.h"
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

std::string sceneFile(const fs::path& root, const char* name, int cubes) {
    Bench maker;
    Desk& desk = maker.desk;
    for (int i = 0; i < cubes; ++i) createEntity(desk.ec, EntityKind::Cube, {});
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

TEST("a scene that will not load ends play first and leaves the open scene as it was, with its path and its history") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere, {});
    desk.state.document.selection.select(added);

    writeText(root / Roots::Folder::scenes / "broken.json", "{ \"version\": ");
    writeText(root / Roots::Folder::scenes / "future.json", "{ \"version\": 999, \"entities\": [] }");
    for (const char* bad : {"broken.json", "future.json", "missing.json"}) {
        desk.open((root / Roots::Folder::scenes / bad).string());
        CHECK(desk.said(std::string("Load failed: scenes/") + bad));
        CHECK(desk.state.document.path == level);
        CHECK(desk.scene().isAlive(added));
        CHECK(countEntities(desk.scene()) == 2);
        CHECK(desk.state.document.commands.undoDepth() == 1);
        CHECK(desk.state.document.selection.active() == added);
        CHECK(desk.state.document.commands.isDirty());
    }

    // The queue stops the session, then opens the scene.
    desk.session.save(desk.ec.frame, desk.state);
    desk.startPlay();
    const std::string torn = (root / Roots::Folder::scenes / "torn.json").string();
    writeText(torn, "{ \"version\": ");
    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Open, torn);
    desk.state.shell.changes.resolve(desk.ec, module);
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    CHECK(desk.said("Load failed: scenes/torn.json"));
    CHECK(!desk.play.isPlaying());
    CHECK(desk.state.document.path == level);
    CHECK(countEntities(desk.scene()) == 2);
}

TEST("the old world stands until the loading screen covers it, and an open given up for another is no failure") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere, {});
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
    CHECK(stood);
    CHECK(desk.state.document.path == other);
    CHECK(countEntities(desk.scene()) == 3);
    CHECK(!desk.state.document.commands.canUndo());
    CHECK(desk.state.project.recentScenes.front() == other);

    ScriptModule module;
    for (const bool running : {false, true}) {
        const std::string& then = running ? other : level;
        desk.session.loadPath(at, desk.state, running ? level : other);
        if (running) at.sceneChange.update(at);
        desk.session.loadPath(at, desk.state, then);
        WAIT_FOR(doneAtFrameStart(desk, module, [&] { return !at.sceneChange.replacing(); }));
        CHECK(desk.state.document.path == then);
        CHECK(countEntities(desk.scene()) == (running ? 3 : 1));
        CHECK(!desk.said("Load failed"));
    }
    at.loading = nullptr;
}

TEST("an open is a clean break: history, selection, eye and lock go, and an import no scene names stays behind") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    desk.open(level);
    const EntityId added = createEntity(desk.ec, EntityKind::Sphere, {});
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

TEST("a copy pastes with its parent and its references in its own scene, and with neither in another, where it stood") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 0);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk   = bench.desk;
    Scene& scene = desk.scene();
    desk.open(level);
    const EntityId holder = createEntity(desk.ec, EntityKind::Empty, {});
    scene.get<Transform>(holder).position = {10.0f, 0.0f, 0.0f};
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube, {}, holder);
    scene.add(cube, Joint{}).connected = holder;
    const auto worldAt = [&](EntityId id) { return glm::vec3(
        HierarchyOperations::computeWorldMatrix(scene, id)[3]
    ); };
    const auto pasted = [&] {
        paste(desk.ec);
        const EntityId active = desk.state.document.selection.active();
        REQUIRE(active);
        return active;
    };

    desk.state.document.selection.select(cube);
    copySelection(desk.ec);
    const EntityId here = pasted();
    CHECK(here != cube);
    CHECK(scene.get<Hierarchy>(here).parent() == holder);
    CHECK(scene.get<Joint>(here).connected == holder);
    CHECK_NEAR(worldAt(here), glm::vec3(10.0f, 0.0f, 0.0f), 1e-5f);
    desk.startPlay();
    desk.stop();
    CHECK(scene.get<Joint>(pasted()).connected == holder);
    scene.destroyEntity(holder);
    CHECK(!scene.get<Joint>(pasted()).connected);

    // The entities of another scene hold the slots that the copy's parent had, and none of them is that parent.
    desk.open(other);
    const EntityId there  = pasted();
    const Hierarchy* link = scene.tryGet<Hierarchy>(there);
    CHECK(!(link && link->parent()));
    CHECK(!scene.get<Joint>(there).connected);
    CHECK_NEAR(worldAt(there), glm::vec3(10.0f, 0.0f, 0.0f), 1e-5f);
    CHECK(desk.resources().isAlive(scene.get<Mesh>(there).mesh));
    CHECK(desk.state.document.commands.undoDepth() == 1);
}

TEST("what would throw a dirty scene away asks first: Save writes it, by a new name if it has none, and Cancel keeps it") {
    const fs::path root     = openProject();
    const std::string level = sceneFile(root, "level.json", 1);
    const std::string other = sceneFile(root, "other.json", 3);
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    desk.open(level);
    createEntity(desk.ec, EntityKind::Sphere, {});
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

    const auto press = [&](ImGuiKey key) {
        pointer.key(key, true);
        frame();
        pointer.key(key, false);
        frame();
    };
    // A Cancel drops only the change that was asked about, and then the next one is asked about.
    const auto cancels = [&] {
        press(ImGuiKey_Escape);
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
    press(ImGuiKey_Enter);
    CHECK(desk.state.document.path == other);
    CHECK(countEntities(desk.scene()) == 3);
    Scene written;
    ResourceManager writtenAssets;
    REQUIRE(SceneSerializer::load(written, writtenAssets, level));
    CHECK(countEntities(written) == 2);

    desk.state.shell.changes.request(WorldChange::New);
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    REQUIRE(desk.state.document.path.empty());

    // The new scene has no file, so its Save asks for a name, and the change waits for that.
    createEntity(desk.ec, EntityKind::Cube, {});
    const int entities = countEntities(desk.scene());
    desk.state.shell.changes.request(WorldChange::New);
    frame();
    press(ImGuiKey_Enter);
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::New);
    CHECK(cancels() == WorldChange::None);
    CHECK(countEntities(desk.scene()) == entities);
    CHECK(desk.state.document.commands.isDirty());
}

TEST("Save As names the scene's file, and the first scene saved is where the game starts") {
    const fs::path root = openProject();
    writeText(root / Project::FILE, "{ \"name\": \"Test\" }");
    Bench bench;
    Desk& desk = bench.desk;
    createEntity(desk.ec, EntityKind::Cube, {});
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
    createEntity(desk.ec, EntityKind::Cube, {});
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

TEST("a script reload in Edit mode takes each behavior through its fields in place, and leaves the world nothing of the old module") {
    // Destroyed after the world, because what the world holds of the module must go before the module does.
    ScriptModule module;
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    REQUIRE(module.load(installModule("game_v1"), &desk.ec.frame.events) == ModuleLoad::Loaded);

    const EntityId crate = createEntity(desk.ec, EntityKind::Cube, {});
    desk.state.document.commands.endGesture();
    ScriptComponent script;
    EntityPlaces places;
    ComponentSerializer::load(parseJson(R"({"behaviors": [
        {"type": "Counter", "properties": {"speed": 3.0, "label": "crate"}}]})"), script, {desk.resources(), places});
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
    nlohmann::json written = ComponentSerializer::save(reloaded, {desk.resources(), places});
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

TEST("a script reload names a behavior that the new code lacks as an error, but not when only a deleted entity had it") {
    ScriptModule module;
    openProject();
    Bench bench;
    Desk&  desk  = bench.desk;
    Scene& scene = desk.scene();
    REQUIRE(module.load(installModule("game_v1"), &desk.ec.frame.events) == ModuleLoad::Loaded);

    // The second build of the module has no Retired.
    const auto retire = [&] {
        const EntityId old = createEntity(desk.ec, EntityKind::Cube, {});
        ScriptComponent script;
        EntityPlaces places;
        ComponentSerializer::load(parseJson(R"({"behaviors": [{"type": "Retired"}]})"), script, {desk.resources(), places});
        REQUIRE(script.behaviors.size() == 1);
        scene.add(old, std::move(script));
        desk.state.document.commands.endGesture();
        return old;
    };
    const auto reload = [&](const char* build) {
        installModule(build);
        desk.state.shell.changes.request(WorldChange::ReloadCode);
        desk.state.shell.changes.resolve(desk.ec, module);
    };
    const int before = countInLog("names the behavior 'Retired'");
    deleteEntity(scene, desk.state, retire());
    desk.state.document.commands.endGesture();
    reload("game_v2");
    CHECK(countInLog("names the behavior 'Retired'") == before);

    reload("game_v1");
    retire();
    reload("game_v2");
    CHECK(countInLog("names the behavior 'Retired'") == before + 1);
}

TEST("a project's first world opens under the loading screen, and a project asked for meanwhile follows with its own") {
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
    CHECK(desk.ec.frame.sceneChange.covered());
    CHECK(desk.state.document.path.empty());

    // As when `vkm new` ends, which may be while a world is covered.
    desk.state.shell.changes.request(WorldChange::OpenProject, two.string());
    // And as when a build of the first project ends.
    desk.state.shell.changes.request(WorldChange::ReloadCode);
    const std::string second = (two / Roots::Folder::scenes / "level.json").string();
    WAIT_FOR(doneAtFrameStart(desk, module, [&] { return desk.state.document.path == second; }));
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    desk.ec.frame.loading = nullptr;

    CHECK(countEntities(desk.scene()) == 3);
    CHECK(desk.state.project.recentScenes.front() == second);
    CHECK(!desk.state.document.commands.isDirty());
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

TEST("the default scene stands in for an entry scene that will not load, which is said, and for one never named") {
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
    CHECK(said[0].source == "scenes/gone.json");

    for (const bool reads : {true, false}) {
        writeText(root / Project::FILE, reads ? R"({"name": "Empty"})" : R"({"name": )");
        Bench empty;
        REQUIRE(ProjectController::open(empty.desk.ec, module, root.string(), Requested));
        empty.desk.ec.frame.sceneChange.update(empty.desk.ec.frame);
        CHECK(empty.desk.scene().entityCount() == failed.desk.scene().entityCount());
        CHECK(empty.desk.state.document.path.empty());
        CHECK(empty.desk.said("project.json did not read") == !reads);
    }
}

// Unsaved changes survive a crash, in a copy of the scene in the user's folder.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "vkm_platform/process/file_lock.h"

#include "actions/asset_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "core/clock.h"
#include "core/input_map.h"
#include "editor_settings.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/landscape/terrain.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "session/project/project_controller.h"
#include "session/scene_recovery.h"
#include "session/world_changes.h"
#include "system/script/module/script_module.h"
#include "undo/settings_edit_command.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

struct Editor : Bench {
    std::string file;

    explicit Editor(const std::filesystem::path& root)
        : file((root / Roots::Folder::scenes / "level.json").string())
    {
        frame.clock.setPaused(true);
        frame.clock.beginFrame();
        if (!std::filesystem::exists(file)) {
            Scene empty;
            ResourceManager none;
            REQUIRE(SceneSerializer::save(empty, none, file));
        }
        desk.open(file);
        REQUIRE(desk.state.document.path == file);
    }

    void frameOf(float seconds) {
        frame.clock.requestStep(static_cast<int>(seconds / frame.clock.fixedStep() + 0.5f));
        frame.clock.beginFrame();
        while (frame.clock.consumeFixedStep()) {}
        desk.session.updateRecoveryCopy(desk.ec.frame, desk.state, desk.play.isPlaying());
    }

    void openNew() {
        desk.session.newScene(desk.ec.frame, desk.state);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        REQUIRE(desk.state.document.path.empty());
    }

    void openEntry() {
        desk.session.openEntryScene(desk.ec.frame, desk.state, Roots::toProjectRelative(file));
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        REQUIRE(desk.state.document.path == file);
    }

    void recover(const std::string& scene) {
        desk.session.recover(desk.ec.frame, desk.state, scene);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
    }

    // Changes the settings as a drag in Project Settings does, before the button is let go.
    void dragSeats(uint32_t players) {
        Project edited = desk.ec.frame.project;
        edited.maxPlayers = players;
        editSettings(desk.ec.frame, desk.state, desk.ec.frame.project, edited, "Edit Project Settings");
    }

    void seat(uint32_t players) {
        dragSeats(players);
        desk.state.document.commands.endGesture();
    }

    uint32_t seatsKept(const std::string& scene) const {
        return SceneRecovery::readSource(copyOf(scene)).edited.maxPlayers;
    }

    std::optional<std::string> offered() {
        return std::exchange(desk.state.project.recoveryOffer, std::nullopt);
    }

    std::filesystem::path copyOf(const std::string& scene) const {
        return SceneRecovery::pathFor(EditorSettings::recoveryFolder(), Roots::projectRoot(), scene);
    }

    std::filesystem::path copy() const { return copyOf(file); }
};

std::vector<std::filesystem::path> filesUnder(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file()) files.push_back(entry.path());
    }
    return files;
}

} // namespace

TEST("a scene with unsaved changes is copied to the user's folder a minute on, and a save takes the copy away") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    const std::string saved = readText(editor.file);

    editor.frameOf(120.0f);
    CHECK(!std::filesystem::exists(editor.copy()));

    createEntity(desk.ec, EntityKind::Cube);
    REQUIRE(desk.state.document.commands.isDirty());
    editor.frameOf(59.0f);
    CHECK(!std::filesystem::exists(editor.copy()));
    editor.frameOf(1.0f);
    REQUIRE(std::filesystem::exists(editor.copy()));
    CHECK(editor.copy().string().rfind(EditorSettings::folder().string(), 0) == 0);
    CHECK(SceneRecovery::isUnsaved(editor.copy(), editor.file, desk.state.project.saved));
    CHECK(holds(editor.file, saved));

    Scene kept;
    ResourceManager keptAssets;
    REQUIRE(SceneSerializer::load(kept, keptAssets, editor.copy().string()));
    int entities = 0;
    kept.forEachEntity([&](EntityId) { ++entities; });
    CHECK(entities == 1);

    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(!std::filesystem::exists(editor.copy()));
    CHECK(!SceneRecovery::isUnsaved(editor.copy(), editor.file, desk.state.project.saved));
}

TEST("a crash's copy is offered when its scene opens again, and Recover brings the changes back unsaved") {
    const std::filesystem::path root = openProject();
    std::vector<float> dug;
    std::string        terrainFile;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
        desk.session.save(desk.ec.frame, desk.state);
        const TerrainHandle land = desk.scene().get<Terrain>(ground).terrain;
        terrainFile = readText(Roots::resolveProjectPath(desk.resources().get(land).name()));
        REQUIRE(!terrainFile.empty());

        desk.resources().edit(land).heights[0] = 3.0f;
        desk.resources().commit(land);
        createEntity(desk.ec, EntityKind::Cube);
        dug = desk.resources().get(land).heights;
        before.frameOf(60.0f);
        REQUIRE(std::filesystem::exists(before.copy()));
        // The editor ends here without a clean close, so nothing deletes the copy.
    }
    CHECK(filesUnder(root / Roots::Folder::scenes).size() == 1);
    const auto terrains = filesUnder(root / Roots::Folder::assets / "terrain");
    REQUIRE(terrains.size() == 1);
    CHECK(holds(terrains[0], terrainFile));

    Editor after(root);
    Desk& desk = after.desk;
    int opened = 0;
    desk.scene().forEachEntity([&](EntityId) { ++opened; });
    CHECK(opened == 1);

    // Choose Recover at the prompt. The world arrives at the end of the frame.
    Pointer pointer;
    pointer.frame([&] { desk.drawDialogs(); });
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame([&] { desk.drawDialogs(); });
    REQUIRE(desk.state.shell.changes.pending() == WorldChange::Recover);
    ScriptModule module;
    desk.state.shell.changes.resolve(desk.ec, module);
    desk.ec.frame.sceneChange.update(desk.ec.frame);

    int recovered = 0;
    TerrainHandle land;
    desk.scene().forEachEntity([&](EntityId) { ++recovered; });
    desk.scene().forEach<Terrain>([&](EntityId, const Terrain& terrain) { land = terrain.terrain; });
    CHECK(recovered == 2);
    REQUIRE(desk.resources().isAlive(land));
    CHECK(desk.resources().get(land).heights == dug);
    CHECK(desk.state.document.commands.isDirty());
    CHECK(desk.said("Recovered the unsaved changes"));
}

TEST("Recover brings back a terrain and a material made since the last save, which no file of the project holds") {
    const std::filesystem::path root = openProject();
    std::vector<float> dug;
    std::string landName;
    std::string woodName;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
        const TerrainHandle land = desk.scene().get<Terrain>(ground).terrain;
        desk.resources().edit(land).heights[0] = 3.0f;
        desk.resources().commit(land);
        dug      = desk.resources().get(land).heights;
        landName = desk.resources().get(land).name();
        // A material that nothing in the scene uses yet.
        const MaterialHandle wood = createNewMaterial(desk.resources(), desk.state);
        desk.resources().edit(wood).roughness = 0.25f;
        desk.resources().commit(wood);
        woodName = desk.resources().get(wood).name();
        before.frameOf(60.0f);
        REQUIRE(std::filesystem::exists(before.copy()));
        REQUIRE(!std::filesystem::exists(root / landName));
        REQUIRE(!std::filesystem::exists(root / woodName));
    }

    Editor after(root);
    Desk& desk = after.desk;
    after.recover(after.file);
    TerrainHandle land;
    desk.scene().forEach<Terrain>([&](EntityId, const Terrain& terrain) { land = terrain.terrain; });
    REQUIRE(desk.resources().isAlive(land));
    CHECK(desk.resources().get(land).name() == landName);
    CHECK(desk.resources().get(land).heights == dug);
    const MaterialHandle wood = desk.resources().findByName<MaterialAsset>(woodName);
    REQUIRE(wood);
    CHECK(desk.resources().get(wood).roughness == 0.25f);
    CHECK(desk.said("Recovered the unsaved changes - save to keep them"));
}

TEST("a kept terrain that does not read is not dropped without a word: Recover says how many did not come back and where they are, and the copy stays, whatever is saved, to be offered again") {
    const std::filesystem::path root = openProject();
    std::string landName;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
        desk.session.save(desk.ec.frame, desk.state);
        const TerrainHandle land = desk.scene().get<Terrain>(ground).terrain;
        desk.resources().edit(land).heights[0] = 3.0f;
        desk.resources().commit(land);
        desk.state.document.commands.markChanged();
        landName = desk.resources().get(land).name();
        before.frameOf(60.0f);
    }

    Editor after(root);
    Desk& desk = after.desk;
    const std::filesystem::path kept = SceneRecovery::terrainsOf(after.copy()) / landName;
    REQUIRE(std::filesystem::exists(kept));
    writeText(kept, "cut short");
    after.recover(after.file);
    CHECK(desk.said("1 asset(s) could not be brought back"));
    CHECK(desk.said(SceneRecovery::terrainsOf(after.copy()).string()));
    CHECK(countInLog("Terrain '" + landName + "' is not brought back") == 1);
    CHECK(desk.resources().findByName<TerrainAsset>(landName));

    // The newer copy has a name of its own, and no save deletes this one.
    after.frameOf(60.0f);
    CHECK(holds(kept, "cut short"));
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(holds(kept, "cut short"));
    createEntity(desk.ec, EntityKind::Cube);
    after.frameOf(60.0f);
    CHECK(holds(kept, "cut short"));
    after.offered();
    desk.open(after.file);
    CHECK(after.offered() == after.file);
}

TEST("a copy not answered outlives a save of another world, which has nothing of it: new edits have a copy of their own, and it is offered again") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Editor after(root);
    Desk& desk = after.desk;
    const std::string kept = readText(after.copy());
    REQUIRE(!kept.empty());

    // Cancel keeps the copy, and new edits do not overwrite it.
    Pointer pointer;
    pointer.frame([&] { desk.drawDialogs(); });
    pointer.key(ImGuiKey_Escape, true);
    pointer.frame([&] { desk.drawDialogs(); });
    createEntity(desk.ec, EntityKind::Sphere);
    after.frameOf(60.0f);
    CHECK(holds(after.copy(), kept));
    CHECK(SceneRecovery::copiesOf(after.copy()).size() == 2u);

    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(holds(after.copy(), kept));
    CHECK(SceneRecovery::copiesOf(after.copy()).size() == 1u);
    REQUIRE(!after.offered());
    desk.open(after.file);
    CHECK(after.offered() == after.file);

    after.recover(after.file);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!std::filesystem::exists(after.copy()));
}

TEST("a copy a kill left after the save's last write has nothing unsaved: it is not offered, and goes") {
    const std::filesystem::path root  = openProject();
    const std::filesystem::path aside = scratch() / "aside";
    std::filesystem::path copy;
    std::string landName;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
        landName = desk.resources().get(desk.scene().get<Terrain>(ground).terrain).name();
        before.frameOf(60.0f);
        copy = before.copy();
        std::filesystem::copy(copy.parent_path(), aside, std::filesystem::copy_options::recursive);
        desk.session.save(desk.ec.frame, desk.state);
        REQUIRE(!std::filesystem::exists(copy));
    }
    const auto leftBehind = [&] {
        std::filesystem::copy(aside, copy.parent_path(), std::filesystem::copy_options::recursive);
        REQUIRE(std::filesystem::exists(copy));
    };
    leftBehind();
    {
        Editor after(root);
        CHECK(!after.offered());
        CHECK(!std::filesystem::exists(copy));
    }

    leftBehind();
    writeText(SceneRecovery::terrainsOf(copy) / landName, "another ground");
    Editor after(root);
    CHECK(after.offered() == after.file);
}

TEST("a save that missed a material leaves the copy, which has it, and the scene's next open offers it") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        Desk& desk = before.desk;
        createEntity(desk.ec, EntityKind::Cube);
        REQUIRE(createNewMaterial(desk.resources(), desk.state));
        before.frameOf(60.0f);
        // A file stands where the folder of the materials was, so none can be written.
        const std::filesystem::path materials = root / Roots::Folder::assets / "materials";
        std::filesystem::rename(materials, root / "aside");
        writeText(materials, "in the way");
        desk.session.save(desk.ec.frame, desk.state);
        std::filesystem::remove(materials);
        std::filesystem::rename(root / "aside", materials);
        REQUIRE(desk.said("but a material could not be written"));
        CHECK(desk.state.document.commands.isDirty());
        CHECK(std::filesystem::exists(before.copy()));
    }
    Editor after(root);
    CHECK(after.offered() == after.file);
}

TEST("a scene renamed outside the editor has its copy offered as its project opens, no other, and comes back under the name it had") {
    const std::filesystem::path root  = openProject();
    const std::filesystem::path moved = root / Roots::Folder::scenes / "moved.json";
    std::string file;
    std::filesystem::path copy;
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
        file = before.file;
        copy = before.copy();
    }
    std::filesystem::rename(file, moved);
    const std::string movedText = readText(moved);
    {
        openProject("another");
        Bench elsewhere;
        Desk& desk = elsewhere.desk;
        desk.session.openEntryScene(desk.ec.frame, desk.state, {});
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        CHECK(!desk.state.project.recoveryOffer);
    }

    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.session.openEntryScene(desk.ec.frame, desk.state, "scenes/moved.json");
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    REQUIRE(desk.state.project.recoveryOffer == file);
    desk.session.recover(desk.ec.frame, desk.state, file);
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    CHECK(desk.state.document.path == file);
    CHECK(desk.scene().entityCount() == 1);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(std::filesystem::exists(file));
    CHECK(holds(moved, movedText));
    CHECK(!std::filesystem::exists(copy));
}

TEST("Don't Save gives the copy up once its change is done: an open that fails leaves the world and the copy, and a new scene and a quit end it") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    ScriptModule module;
    WorldChanges& changes = desk.state.shell.changes;
    const auto doNotSave = [&](WorldChange change, const std::string& target) {
        changes.resolve(desk.ec, module);
        changes.request(change, target);
        REQUIRE(changes.waitsOnPrompt(desk.state, desk.ec.frame.project));
        changes.discard();
        changes.resolve(desk.ec, module);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
    };
    createEntity(desk.ec, EntityKind::Cube);
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copy()));

    doNotSave(WorldChange::Open, (root / Roots::Folder::scenes / "gone.json").string());
    CHECK(desk.state.document.commands.isDirty());
    CHECK(std::filesystem::exists(editor.copy()));
    doNotSave(WorldChange::New, {});
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(!std::filesystem::exists(editor.copy()));

    createEntity(desk.ec, EntityKind::Cube);
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copyOf({})));
    doNotSave(WorldChange::Quit, {});
    CHECK(desk.ec.frame.ending);
    CHECK(!std::filesystem::exists(editor.copyOf({})));
}

TEST("an offer closed is no answer: the copy outlives a clean close and a new scene, and is offered again, while a copy written here goes with its changes") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Editor after(root);
    Desk& desk = after.desk;
    const std::string kept = readText(after.copy());
    REQUIRE(after.offered() == after.file);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(holds(after.copy(), kept));
    after.openNew();
    CHECK(holds(after.copy(), kept));
    CHECK(!after.offered());
    desk.open(after.file);
    CHECK(after.offered() == after.file);

    // The next copy is this session's.
    desk.session.discardRecovery();
    CHECK(!std::filesystem::exists(after.copy()));
    createEntity(desk.ec, EntityKind::Sphere);
    after.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(after.copy()));
    desk.session.save(desk.ec.frame, desk.state);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(!std::filesystem::exists(after.copy()));
}

TEST("a scene never saved is offered back where the project opens on its entry scene, and no other scene's save, nor a new scene and its changes, takes its copy") {
    const std::filesystem::path root = openProject();
    size_t entities = 0;
    {
        Editor before(root);
        before.openNew();
        createEntity(before.desk.ec, EntityKind::Cube);
        entities = before.desk.scene().entityCount();
        before.frameOf(60.0f);
        REQUIRE(std::filesystem::exists(before.copyOf({})));
    }
    Editor after(root);
    Desk& desk = after.desk;
    const std::string kept = readText(after.copyOf({}));
    CHECK(!after.offered());
    after.openEntry();
    CHECK(after.offered() == std::string());

    // The prompt was closed without an answer, and another scene was saved.
    createEntity(desk.ec, EntityKind::Sphere);
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(holds(after.copyOf({}), kept));

    // A new scene is not the one that the crash left. That one is offered, and neither the new scene's changes nor its first save goes over the copy.
    after.openNew();
    CHECK(after.offered() == std::string());
    createEntity(desk.ec, EntityKind::Sphere);
    after.frameOf(60.0f);
    CHECK(holds(after.copyOf({}), kept));
    const std::string second = (root / Roots::Folder::scenes / "second.json").string();
    desk.session.saveAs(desk.ec.frame, desk.state, second);
    CHECK(holds(after.copyOf({}), kept));

    // It is an untitled scene with unsaved changes again, and its first save deletes the copy.
    after.recover({});
    CHECK(desk.state.document.path.empty());
    CHECK(desk.scene().entityCount() == entities);
    CHECK(desk.state.document.commands.isDirty());
    const std::string third = (root / Roots::Folder::scenes / "third.json").string();
    desk.session.saveAs(desk.ec.frame, desk.state, third);
    CHECK(!std::filesystem::exists(after.copyOf({})));
}

TEST("the scene's own copy is offered before the untitled one's, which waits for the next time") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    {
        Editor again(root);
        again.openNew();
        createEntity(again.desk.ec, EntityKind::Cube);
        again.frameOf(60.0f);
    }
    Editor after(root);
    after.openEntry();
    CHECK(after.offered() == after.file);
    after.openEntry();
    CHECK(after.offered() == std::string());
}

TEST("a project that opens names the other scene that a crash left unsaved, and that scene offers its copy when it is opened") {
    const std::filesystem::path root = openProject();
    const std::string cellar = (root / Roots::Folder::scenes / "cellar.json").string();
    std::filesystem::path copy;
    {
        Editor before(root);
        before.desk.session.saveAs(before.desk.ec.frame, before.desk.state, cellar);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
        copy = before.copyOf(cellar);
    }
    const auto namesCellar = [&](const std::string& entryScene) {
        Bench opened;
        Desk& desk = opened.desk;
        desk.session.openEntryScene(desk.ec.frame, desk.state, entryScene);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        return desk.said("without saving scenes/cellar.json: open the scene to recover its changes");
    };
    CHECK(namesCellar("scenes/level.json"));
    CHECK(namesCellar({}));
    CHECK(!namesCellar("scenes/cellar.json"));

    Editor after(root);
    after.openNew();
    CHECK(!after.desk.said("without saving"));
    after.openEntry();
    CHECK(!after.offered());
    after.desk.open(cellar);
    CHECK(after.offered() == cellar);

    writeText(cellar, readText(copy));
    CHECK(!namesCellar("scenes/level.json"));
}

TEST("a project that opens offers its entry scene's copy, and names each other scene that a crash left unsaved in the log too") {
    const std::filesystem::path root = openProject();
    for (const char* scene : {"attic.json", "cellar.json", "level.json"}) {
        Editor before(root);
        Desk& desk = before.desk;
        desk.session.saveAs(desk.ec.frame, desk.state, (root / Roots::Folder::scenes / scene).string());
        createEntity(desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Bench bench;
    Desk& desk = bench.desk;
    desk.session.openEntryScene(desk.ec.frame, desk.state, "scenes/level.json");
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    CHECK(desk.state.project.recoveryOffer == (root / Roots::Folder::scenes / "level.json").string());
    for (const char* scene : {"scenes/attic.json", "scenes/cellar.json"}) {
        CHECK(desk.said(std::string("without saving ") + scene));
        CHECK(countInLog(std::string("without saving ") + scene) == 1);
    }
    CHECK(!desk.said("without saving scenes/level.json"));
}

TEST("an offer goes with its project: opened under it, another shows none, and the copy waits for the first to open again") {
    const auto projectOf = [](const std::string& name) {
        const std::filesystem::path root = openProject(name);
        writeText(root / Project::FILE, R"({"name": ")" + name + R"(", "entryScene": "scenes/level.json"})");
        Editor maker(root);
        return root;
    };
    const std::filesystem::path two = projectOf("two");
    const std::filesystem::path one = projectOf("one");
    {
        Editor before(one);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    Pointer pointer;
    const auto frame = [&] {
        desk.state.shell.changes.resolve(desk.ec, module);
        pointer.frame([&] { desk.drawDialogs(); });
        desk.ec.frame.sceneChange.update(desk.ec.frame);
    };
    const auto open = [&](const std::filesystem::path& root) {
        desk.state.shell.changes.request(WorldChange::OpenProject, root.string());
        for (int i = 0; i < 4; ++i) frame();
        REQUIRE(std::filesystem::equivalent(Roots::projectRoot(), root));
    };
    REQUIRE(ProjectController::open(desk.ec, module, one.string(), ProjectController::OpenKind::Requested));
    for (int i = 0; i < 3; ++i) frame();
    REQUIRE(ImGui::GetTopMostPopupModal());

    open(two);
    CHECK(!ImGui::GetTopMostPopupModal());
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    for (int i = 0; i < 3; ++i) frame();
    CHECK(std::filesystem::equivalent(desk.state.document.path, two / "scenes/level.json"));
    CHECK(desk.scene().entityCount() == 0);

    open(one);
    CHECK(desk.state.project.recoveryOffer == desk.state.document.path);
}

TEST("a save writes the copy first, so one that fails leaves a copy of every change, under the name a Save As gave the scene, and that one alone") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    createEntity(desk.ec, EntityKind::Cube);
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copy()));
    createEntity(desk.ec, EntityKind::Sphere);

    // A folder stands where the file would be, so nothing can be written there.
    const std::string taken = (root / Roots::Folder::scenes / "taken.json").string();
    std::filesystem::create_directories(std::filesystem::path(taken) / "in");
    desk.session.saveAs(desk.ec.frame, desk.state, taken);
    REQUIRE(desk.said("Save failed"));
    Scene kept;
    ResourceManager keptAssets;
    REQUIRE(SceneSerializer::load(kept, keptAssets, editor.copyOf(taken).string()));
    CHECK(kept.entityCount() == 2);
    CHECK(!std::filesystem::exists(editor.copy()));
}

TEST("Play keeps a copy of the unsaved changes before the game runs, and the minute goes on after Stop") {
    Editor editor(openProject());
    Desk& desk = editor.desk;
    createEntity(desk.ec, EntityKind::Cube);
    editor.frameOf(40.0f);
    REQUIRE(!std::filesystem::exists(editor.copy()));
    desk.startPlay();
    REQUIRE(std::filesystem::exists(editor.copy()));
    const std::string kept = readText(editor.copy());

    // What the game's world gets is not the person's work.
    createEntity(desk.ec, EntityKind::Sphere);
    desk.session.updateRecoveryCopy(desk.ec.frame, desk.state, true);
    desk.session.leaveCopy(desk.ec.frame, desk.state, true);
    CHECK(holds(editor.copy(), kept));
    desk.stop();
    createEntity(desk.ec, EntityKind::Sphere);
    editor.frameOf(20.0f);
    CHECK(!holds(editor.copy(), kept));
}

TEST("a copy that holds every change is not written again, after a play neither, and one made while a gesture was open is") {
    Editor editor(openProject());
    Desk& desk = editor.desk;
    const auto writtenNow = [&] {
        std::filesystem::remove(editor.copy());
        editor.frameOf(60.0f);
        return std::filesystem::exists(editor.copy());
    };
    createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    CHECK(writtenNow());
    CHECK(!writtenNow());
    desk.startPlay();
    desk.stop();
    CHECK(!writtenNow());
    createEntity(desk.ec, EntityKind::Cube);
    CHECK(writtenNow());
    REQUIRE(desk.state.document.commands.mergeTarget() != nullptr);
    CHECK(writtenNow());
}

TEST("an editor that ends without asking leaves a copy of the last edits, and a quit that gave them up leaves none") {
    Editor editor(openProject());
    Desk& desk = editor.desk;
    createEntity(desk.ec, EntityKind::Cube);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(std::filesystem::exists(editor.copy()));
    desk.session.giveUpChanges(desk.ec.frame, desk.state);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(!std::filesystem::exists(editor.copy()));
}

TEST("the project's unsaved settings are copied where the scene has no change too, and Recover brings them back as one step, which leaves what project.json got since") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        Desk& desk = before.desk;
        const Project& project = desk.ec.frame.project;
        Project edited = project;
        edited.maxPlayers      = 4;
        edited.actions         = {{"Jump", {InputBinding::key(Vkm::Platform::Key::Space)}}};
        edited.render.exposure = 3.0f;
        editSettings(desk.ec.frame, desk.state, project, edited, "Edit Project Settings");
        REQUIRE(!desk.state.document.commands.isDirty());
        before.frameOf(60.0f);
        REQUIRE(std::filesystem::exists(before.copy()));
    }
    Editor after(root);
    Desk& desk = after.desk;
    REQUIRE(after.offered() == after.file);
    Project& project = desk.ec.frame.project;
    project.maxPlayers       = 6;
    project.tickRate         = 30;
    project.render.bloom     = false;
    desk.state.project.saved = project;

    after.recover(after.file);
    CHECK(project.maxPlayers == 4u);
    CHECK(desk.ec.frame.input.bindings("Jump").size() == 1u);
    CHECK(project.render.exposure == 3.0f);
    CHECK(project.tickRate == 30u);
    CHECK(!project.render.bloom);
    // Once project.json has the edit too, the copy brings nothing.
    CHECK(!SceneRecovery::isUnsaved(after.copy(), after.file, project));
    REQUIRE(desk.state.document.commands.undoDepth() == 1u);
    desk.state.document.commands.undo(desk.scene(), desk.state);
    CHECK(project.maxPlayers == 6u);
    CHECK(!desk.state.project.unsaved(project));
}

TEST("the copy stays while project.json is refused, and goes with the save that writes the settings, or the quit that gives them up") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    editor.seat(4);
    desk.session.save(desk.ec.frame, desk.state);
    editor.seat(6);
    createEntity(desk.ec, EntityKind::Cube);
    editor.frameOf(60.0f);
    writeText(root / Project::FILE, R"({"name": "theirs"})");
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(std::filesystem::exists(editor.copy()));
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!std::filesystem::exists(editor.copy()));

    editor.seat(8);
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copy()));
    ScriptModule module;
    WorldChanges& changes = desk.state.shell.changes;
    changes.request(WorldChange::Quit);
    REQUIRE(changes.waitsOnPrompt(desk.state, desk.ec.frame.project));
    changes.discard();
    changes.resolve(desk.ec, module);
    REQUIRE(desk.ec.frame.ending);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(!std::filesystem::exists(editor.copy()));
}

TEST("settings changed while a game plays go into the copy once the edit is over, or at once as the editor ends, and the rest of it stays as it was") {
    Editor editor(openProject());
    Desk& desk = editor.desk;
    createNewMaterial(desk.resources(), desk.state);
    createEntity(desk.ec, EntityKind::Cube);
    editor.seat(4);
    desk.startPlay();
    REQUIRE(editor.seatsKept(editor.file) == 4u);
    const std::string kept = readText(editor.copy());
    const auto assets = SceneRecovery::readSource(editor.copy()).assets;
    REQUIRE(assets.size() == 1u);

    createEntity(desk.ec, EntityKind::Sphere);
    editor.dragSeats(6);
    editor.frameOf(0.02f);
    CHECK(editor.seatsKept(editor.file) == 4u);
    desk.state.document.commands.endGesture();
    editor.frameOf(0.02f);
    CHECK(editor.seatsKept(editor.file) == 6u);

    editor.dragSeats(8);
    desk.session.leaveCopy(desk.ec.frame, desk.state, true);
    CHECK(editor.seatsKept(editor.file) == 8u);
    CHECK(holds(editor.copy(), kept));
    CHECK(SceneRecovery::readSource(editor.copy()).assets == assets);
}

TEST("settings changed in a game that began with nothing unsaved get a copy with the scene from its file, never the game's world, and nothing is offered once they are undone") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        Desk& desk = before.desk;
        createEntity(desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
        undo(desk.ec);
        REQUIRE(std::filesystem::exists(before.copy()));
        desk.startPlay();
        createEntity(desk.ec, EntityKind::Sphere);
        before.frameOf(60.0f);
        // The changes in the old one were undone.
        CHECK(!std::filesystem::exists(before.copy()));

        before.seat(4);
        before.frameOf(0.02f);
        CHECK(holds(before.copy(), readText(before.file)));
        CHECK(SceneRecovery::isUnsaved(before.copy(), before.file, desk.state.project.saved));
        undo(desk.ec);
        before.frameOf(0.02f);
        CHECK(!SceneRecovery::isUnsaved(before.copy(), before.file, desk.state.project.saved));
        before.seat(6);
        before.frameOf(0.02f);
    }
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    after.recover(after.file);
    CHECK(after.desk.ec.frame.project.maxPlayers == 6u);
    CHECK(after.desk.scene().entityCount() == 0u);
}

TEST("settings changed in a game on a scene never saved get a copy with the default scene, which is offered as the project opens") {
    const std::filesystem::path root = openProject();
    size_t entities = 0;
    {
        Editor before(root);
        before.openNew();
        entities = before.desk.scene().entityCount();
        before.desk.startPlay();
        createEntity(before.desk.ec, EntityKind::Cube);
        before.seat(4);
        before.frameOf(0.02f);
    }
    Editor after(root);
    after.openEntry();
    REQUIRE(after.offered() == std::string{});
    after.recover({});
    CHECK(after.desk.ec.frame.project.maxPlayers == 4u);
    CHECK(after.desk.scene().entityCount() == entities);
}

TEST("settings still unsaved as another scene opens are in its copy at once") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    editor.seat(6);
    editor.frameOf(60.0f);
    REQUIRE(editor.seatsKept(editor.file) == 6u);

    const std::string next = (root / Roots::Folder::scenes / "next.json").string();
    std::filesystem::copy_file(editor.file, next);
    desk.open(next);
    editor.frameOf(0.02f);
    CHECK(!std::filesystem::exists(editor.copy()));
    CHECK(editor.seatsKept(next) == 6u);
}

TEST("settings that are unsaved as Recover brings a scene back are in its copy at once") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    after.seat(4);
    after.recover(after.file);
    REQUIRE(after.desk.ec.frame.project.maxPlayers == 4u);
    after.frameOf(0.02f);
    CHECK(SceneRecovery::readSource(after.copy()).edited.maxPlayers == 4u);
}

TEST("two crashes leave two copies of one scene: the newer is offered first, and the older once that one is answered") {
    const std::filesystem::path root = openProject();
    {
        Editor first(root);
        createEntity(first.desk.ec, EntityKind::Cube);
        first.frameOf(60.0f);
        std::filesystem::last_write_time(first.copy(), std::filesystem::last_write_time(first.copy()) - std::chrono::hours(1));
    }
    {
        Editor second(root);
        createEntity(second.desk.ec, EntityKind::Cube);
        createEntity(second.desk.ec, EntityKind::Cube);
        second.frameOf(60.0f);
    }
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    after.recover(after.file);
    CHECK(after.desk.scene().entityCount() == 2u);
    after.desk.session.save(after.desk.ec.frame, after.desk.state);
    after.desk.open(after.file);
    REQUIRE(after.offered() == after.file);
    after.recover(after.file);
    CHECK(after.desk.scene().entityCount() == 1u);
}

TEST("of two crashes' copies of one scene, Discard gives up the newer alone, and the older is offered next") {
    const std::filesystem::path root = openProject();
    {
        Editor first(root);
        createEntity(first.desk.ec, EntityKind::Cube);
        first.frameOf(60.0f);
        std::filesystem::last_write_time(first.copy(), std::filesystem::last_write_time(first.copy()) - std::chrono::hours(1));
    }
    {
        Editor second(root);
        createEntity(second.desk.ec, EntityKind::Cube);
        createEntity(second.desk.ec, EntityKind::Cube);
        second.frameOf(60.0f);
    }
    {
        Editor discarding(root);
        REQUIRE(discarding.offered() == discarding.file);
        discarding.desk.session.discardRecovery();
    }
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    after.recover(after.file);
    CHECK(after.desk.scene().entityCount() == 1u);
}

TEST("a copy whose editor still runs is neither offered to a second editor nor deleted by it, and is offered once the first is gone") {
    const std::filesystem::path root = openProject();
    std::filesystem::path copy;
    {
        Editor first(root);
        createEntity(first.desk.ec, EntityKind::Cube);
        first.frameOf(60.0f);
        copy = first.copy();
        REQUIRE(std::filesystem::exists(copy));
        CHECK(!SceneRecovery::claim(copy).held());
    }
    {
        // As the first editor would hold it.
        const Vkm::Platform::FileLock claim = SceneRecovery::claim(copy);
        REQUIRE(claim.held());
        Editor second(root);
        CHECK(!second.offered());
        second.desk.session.discardRecovery();
        second.recover(second.file);
        CHECK(second.desk.scene().entityCount() == 0u);
        createEntity(second.desk.ec, EntityKind::Cube);
        createEntity(second.desk.ec, EntityKind::Cube);
        second.frameOf(60.0f);
        second.desk.session.save(second.desk.ec.frame, second.desk.state);
        CHECK(!second.desk.state.document.commands.isDirty());
        CHECK(std::filesystem::exists(copy));
    }
    {
        // Where nobody can lock it either, as on a disk that takes no locks: no file can be locked where a folder is.
        const std::filesystem::path lock = std::filesystem::path(copy).concat(".lock");
        std::filesystem::remove(lock);
        std::filesystem::create_directory(lock);
        REQUIRE(!SceneRecovery::claim(copy).held());
        CHECK(Editor(root).offered().has_value());
        std::filesystem::remove(lock);
    }
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    after.recover(after.file);
    CHECK(after.desk.scene().entityCount() == 1u);
}

TEST("Discard and Recover touch the copy that was offered and no other, also when another editor has taken it since") {
    const std::filesystem::path root = openProject();
    std::filesystem::path older;
    {
        Editor first(root);
        createEntity(first.desk.ec, EntityKind::Cube);
        first.frameOf(60.0f);
        older = first.copy();
        std::filesystem::last_write_time(older, std::filesystem::last_write_time(older) - std::chrono::hours(1));
    }
    {
        Editor second(root);
        createEntity(second.desk.ec, EntityKind::Cube);
        createEntity(second.desk.ec, EntityKind::Cube);
        second.frameOf(60.0f);
    }
    const std::vector<std::filesystem::path> copies = SceneRecovery::copiesOf(older);
    REQUIRE(copies.size() == 2u);
    Editor after(root);
    REQUIRE(after.offered() == after.file);
    {
        const Vkm::Platform::FileLock taken = SceneRecovery::claim(copies.front());
        REQUIRE(taken.held());
        after.desk.session.discardRecovery();
        after.recover(after.file);
        CHECK(after.desk.scene().entityCount() == 0u);
    }
    CHECK(SceneRecovery::copiesOf(older) == copies);
    after.desk.session.discardRecovery();
    CHECK(SceneRecovery::copiesOf(older) == std::vector<std::filesystem::path>{older});
}

TEST("a copy is claimed from the moment that Recover begins to load it, and for as long as its changes are unsaved") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
    }
    Editor after(root);
    Desk& desk = after.desk;
    REQUIRE(after.offered() == after.file);
    desk.session.recover(desk.ec.frame, desk.state, after.file);
    CHECK(desk.scene().entityCount() == 0u);
    CHECK(SceneRecovery::claim(after.copy()).heldElsewhere());
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    REQUIRE(desk.scene().entityCount() == 1u);
    CHECK(SceneRecovery::claim(after.copy()).heldElsewhere());
}

TEST("a scene that does not load is offered its copy, as the project's first world and from File > Open") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
        writeText(before.file, "cut short");
    }
    Bench bench;
    Desk& desk = bench.desk;
    const std::string file = (root / Roots::Folder::scenes / "level.json").string();
    desk.session.openEntryScene(desk.ec.frame, desk.state, Roots::toProjectRelative(file));
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    REQUIRE(desk.state.document.path.empty());
    CHECK(std::exchange(desk.state.project.recoveryOffer, std::nullopt) == file);
    desk.open(file);
    CHECK(desk.state.project.recoveryOffer == file);
}

TEST("Recover names the files that changed since the crash, which a save then writes over") {
    const std::filesystem::path root = openProject();
    std::string wood;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const MaterialHandle made = createNewMaterial(desk.resources(), desk.state);
        desk.session.save(desk.ec.frame, desk.state);
        wood = desk.resources().get(made).name();
        desk.resources().edit(made).roughness = 0.25f;
        desk.resources().commit(made);
        createEntity(desk.ec, EntityKind::Cube);
        before.frameOf(60.0f);
        writeText(root / wood, R"({"roughness": 0.75})");
        writeText(before.file, readText(before.file) + "\n");
    }
    Editor after(root);
    Desk& desk = after.desk;
    after.recover(after.file);
    CHECK(desk.said("but 2 file(s) changed since, which a save writes over"));
    CHECK(countInLog("level.json changed since the editor that kept the copy last read or saved it") == 1);
    CHECK(countInLog(wood + " changed since the editor that kept the copy last read or saved it") == 1);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(readText(root / wood).find("0.25") != std::string::npos);
}

// Unsaved changes survive a crash, in a copy of the scene in the user's folder.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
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

    // Changes the settings as a drag in Project Settings does.
    void seat(uint32_t players) {
        Project edited = desk.ec.frame.project;
        edited.maxPlayers = players;
        editSettings(desk.ec.frame, desk.state, desk.ec.frame.project, edited, "Edit Project Settings");
        desk.state.document.commands.endGesture();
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

TEST("a scene with unsaved changes has a copy in the user's folder a minute on, until all of it is saved") {
    const std::filesystem::path root  = openProject();
    const std::filesystem::path aside = scratch() / "aside";
    std::filesystem::path copy;
    std::string landName;
    {
        Editor editor(root);
        Desk& desk = editor.desk;
        const std::string saved = readText(editor.file);
        copy = editor.copy();

        editor.frameOf(120.0f);
        CHECK(!std::filesystem::exists(copy));

        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain, {});
        landName = desk.resources().get(desk.scene().get<Terrain>(ground).terrain).name();
        REQUIRE(desk.state.document.commands.isDirty());
        editor.frameOf(59.0f);
        CHECK(!std::filesystem::exists(copy));
        editor.frameOf(1.0f);
        REQUIRE(std::filesystem::exists(copy));
        CHECK(copy.string().rfind(EditorSettings::folder().string(), 0) == 0);
        CHECK(holds(editor.file, saved));

        Scene kept;
        ResourceManager keptAssets;
        REQUIRE(SceneSerializer::load(kept, keptAssets, copy.string()));
        CHECK(kept.entityCount() == 1u);

        std::filesystem::copy(copy.parent_path(), aside, std::filesystem::copy_options::recursive);
        desk.session.save(desk.ec.frame, desk.state);
        CHECK(!desk.state.document.commands.isDirty());
        CHECK(!std::filesystem::exists(copy));
    }

    // As a kill between the save's last write and the copy's end leaves it.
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

TEST("a crash's copy is offered when its scene opens or does not load, and Recover brings every change back unsaved") {
    const std::filesystem::path root = openProject();
    std::map<std::string, std::vector<float>> dug;
    std::string terrainFile;
    std::string woodName;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain, {});
        desk.session.save(desk.ec.frame, desk.state);
        const TerrainHandle land = desk.scene().get<Terrain>(ground).terrain;
        terrainFile = readText(Roots::resolveProjectPath(desk.resources().get(land).name()));
        REQUIRE(!terrainFile.empty());

        // No file of the project holds the second terrain and the material, which nothing in the scene uses.
        const TerrainHandle moor = desk.scene().get<Terrain>(createEntity(desk.ec, EntityKind::Terrain, {})).terrain;
        for (const TerrainHandle terrain : {land, moor}) {
            desk.resources().edit(terrain).heights[0] = 3.0f;
            desk.resources().commit(terrain);
            dug[desk.resources().get(terrain).name()] = desk.resources().get(terrain).heights;
        }
        const MaterialHandle wood = createNewMaterial(desk.resources(), desk.state);
        desk.resources().edit(wood).roughness = 0.25f;
        desk.resources().commit(wood);
        woodName = desk.resources().get(wood).name();
        before.frameOf(60.0f);
        REQUIRE(std::filesystem::exists(before.copy()));
        // The editor ends here without a clean close, so nothing deletes the copy.
    }
    CHECK(filesUnder(root / Roots::Folder::scenes).size() == 1);
    const auto terrains = filesUnder(root / Roots::Folder::assets / "terrain");
    REQUIRE(terrains.size() == 1);
    CHECK(holds(terrains[0], terrainFile));
    REQUIRE(!std::filesystem::exists(root / woodName));

    std::string file;
    {
        Editor after(root);
        Desk& desk = after.desk;
        file = after.file;
        CHECK(desk.scene().entityCount() == 1u);

        // Choose Recover at the prompt. The world arrives at the end of the frame.
        Pointer pointer;
        pointer.frame([&] { desk.drawDialogs(); });
        pointer.key(ImGuiKey_Enter, true);
        pointer.frame([&] { desk.drawDialogs(); });
        REQUIRE(desk.state.shell.changes.pending() == WorldChange::Recover);
        ScriptModule module;
        desk.state.shell.changes.resolve(desk.ec, module);
        desk.ec.frame.sceneChange.update(desk.ec.frame);

        CHECK(desk.scene().entityCount() == 2u);
        desk.scene().forEach<Terrain>([&](EntityId, const Terrain& terrain) {
            REQUIRE(desk.resources().isAlive(terrain.terrain));
            const TerrainAsset& land = desk.resources().get(terrain.terrain);
            CHECK(land.heights == dug[land.name()]);
        });
        const MaterialHandle wood = desk.resources().findByName<MaterialAsset>(woodName);
        REQUIRE(wood);
        CHECK(desk.resources().get(wood).roughness == 0.25f);
        CHECK(desk.state.document.commands.isDirty());
        CHECK(desk.said("Recovered the unsaved changes - save to keep them"));
    }

    // The scene does not load as the project's first world, nor from File > Open.
    writeText(file, "cut short");
    Bench bench;
    Desk& desk = bench.desk;
    desk.session.openEntryScene(desk.ec.frame, desk.state, Roots::toProjectRelative(file));
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    REQUIRE(desk.state.document.path.empty());
    CHECK(std::exchange(desk.state.project.recoveryOffer, std::nullopt) == file);
    desk.open(file);
    CHECK(desk.state.project.recoveryOffer == file);
}

TEST("a kept terrain that does not read is not dropped without a word: Recover says how many did not come back and where they are, and the copy stays, whatever is saved, to be offered again") {
    const std::filesystem::path root = openProject();
    std::string landName;
    {
        Editor before(root);
        Desk& desk = before.desk;
        const EntityId ground = createEntity(desk.ec, EntityKind::Terrain, {});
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
    createEntity(desk.ec, EntityKind::Cube, {});
    after.frameOf(60.0f);
    CHECK(holds(kept, "cut short"));
    after.offered();
    desk.open(after.file);
    CHECK(after.offered() == after.file);
}

TEST("a copy not answered is kept and offered again, whatever the editor saves, opens or keeps meanwhile") {
    const std::filesystem::path root = openProject();
    {
        Editor before(root);
        createEntity(before.desk.ec, EntityKind::Cube, {});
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
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(holds(after.copy(), kept));
    createEntity(desk.ec, EntityKind::Sphere, {});
    after.frameOf(60.0f);
    CHECK(holds(after.copy(), kept));
    CHECK(SceneRecovery::copiesOf(after.copy()).size() == 2u);

    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(holds(after.copy(), kept));
    CHECK(SceneRecovery::copiesOf(after.copy()).size() == 1u);
    after.openNew();
    CHECK(holds(after.copy(), kept));
    REQUIRE(!after.offered());
    desk.open(after.file);
    CHECK(after.offered() == after.file);

    after.recover(after.file);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!std::filesystem::exists(after.copy()));
}

TEST("a scene never saved is offered back where the project opens on its entry scene, and no other scene's save, nor a new scene and its changes, takes its copy") {
    const std::filesystem::path root = openProject();
    size_t entities = 0;
    {
        Editor before(root);
        before.openNew();
        createEntity(before.desk.ec, EntityKind::Cube, {});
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
    createEntity(desk.ec, EntityKind::Sphere, {});
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(!desk.state.document.commands.isDirty());
    CHECK(holds(after.copyOf({}), kept));

    // A new scene is not the one that the crash left. That one is offered, and neither the new scene's changes nor its first save goes over the copy.
    after.openNew();
    CHECK(after.offered() == std::string());
    createEntity(desk.ec, EntityKind::Sphere, {});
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

TEST("a project that opens offers its entry scene's copy, and names each other scene that a crash left unsaved") {
    const std::filesystem::path root = openProject();
    const std::vector<std::string> scenes = {"scenes/attic.json", "scenes/cellar.json", "scenes/level.json"};
    for (const std::string& scene : scenes) {
        Editor before(root);
        Desk& desk = before.desk;
        desk.session.saveAs(desk.ec.frame, desk.state, (root / scene).string());
        createEntity(desk.ec, EntityKind::Cube, {});
        before.frameOf(60.0f);
    }
    const auto namedOver = [&](const std::string& entryScene) {
        Bench opened;
        Desk& desk = opened.desk;
        desk.session.openEntryScene(desk.ec.frame, desk.state, entryScene);
        desk.ec.frame.sceneChange.update(desk.ec.frame);
        std::vector<std::string> named;
        for (const std::string& scene : scenes) {
            if (desk.said("without saving " + scene + ": open the scene to recover its changes")) named.push_back(scene);
        }
        return named;
    };
    CHECK(namedOver("scenes/level.json") == std::vector<std::string>{"scenes/attic.json", "scenes/cellar.json"});
    for (const char* scene : {"scenes/attic.json", "scenes/cellar.json"}) {
        CHECK(countInLog(std::string("without saving ") + scene) == 1);
    }
    CHECK(namedOver("scenes/cellar.json") == std::vector<std::string>{"scenes/attic.json", "scenes/level.json"});
    CHECK(namedOver({}) == scenes);

    const std::string cellar = (root / "scenes/cellar.json").string();
    {
        Editor after(root);
        after.openNew();
        CHECK(!after.desk.said("without saving"));
        after.openEntry();
        CHECK(after.offered() == after.file);
        after.desk.open(cellar);
        CHECK(after.offered() == cellar);
        writeText(cellar, readText(after.copyOf(cellar)));
    }
    CHECK(namedOver("scenes/level.json") == std::vector<std::string>{"scenes/attic.json"});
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
        createEntity(before.desk.ec, EntityKind::Cube, {});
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

TEST("a save that fails in part or whole leaves one copy of every change, under the name that it was saved as") {
    const std::filesystem::path root = openProject();
    Editor editor(root);
    Desk& desk = editor.desk;
    createEntity(desk.ec, EntityKind::Cube, {});
    REQUIRE(createNewMaterial(desk.resources(), desk.state));
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copy()));

    // A file stands where the folder of the materials was, so none can be written.
    const std::filesystem::path materials = root / Roots::Folder::assets / "materials";
    std::filesystem::rename(materials, root / "aside");
    writeText(materials, "in the way");
    desk.session.save(desk.ec.frame, desk.state);
    std::filesystem::remove(materials);
    std::filesystem::rename(root / "aside", materials);
    REQUIRE(desk.said("but a material could not be written"));
    CHECK(desk.state.document.commands.isDirty());
    CHECK(SceneRecovery::isUnsaved(editor.copy(), editor.file, desk.state.project.saved));

    // A folder stands where the file would be, so nothing can be written there.
    createEntity(desk.ec, EntityKind::Sphere, {});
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
    createEntity(desk.ec, EntityKind::Cube, {});
    editor.frameOf(40.0f);
    REQUIRE(!std::filesystem::exists(editor.copy()));
    desk.startPlay();
    REQUIRE(std::filesystem::exists(editor.copy()));
    const std::string kept = readText(editor.copy());

    // What the game's world gets is not the person's work.
    createEntity(desk.ec, EntityKind::Sphere, {});
    desk.session.updateRecoveryCopy(desk.ec.frame, desk.state, true);
    desk.session.leaveCopy(desk.ec.frame, desk.state, true);
    CHECK(holds(editor.copy(), kept));
    desk.stop();
    createEntity(desk.ec, EntityKind::Sphere, {});
    editor.frameOf(20.0f);
    CHECK(!holds(editor.copy(), kept));
}

TEST("an editor that ends without asking leaves a copy of the last edits, and Don't Save deletes it once its change is done") {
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
    createEntity(desk.ec, EntityKind::Cube, {});
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    REQUIRE(std::filesystem::exists(editor.copy()));

    doNotSave(WorldChange::Open, (root / Roots::Folder::scenes / "gone.json").string());
    CHECK(desk.state.document.commands.isDirty());
    CHECK(std::filesystem::exists(editor.copy()));
    doNotSave(WorldChange::New, {});
    CHECK(!desk.state.document.commands.isDirty());
    CHECK(!std::filesystem::exists(editor.copy()));

    createEntity(desk.ec, EntityKind::Cube, {});
    editor.seat(8);
    editor.frameOf(60.0f);
    REQUIRE(std::filesystem::exists(editor.copyOf({})));
    doNotSave(WorldChange::Quit, {});
    CHECK(desk.ec.frame.ending);
    desk.session.leaveCopy(desk.ec.frame, desk.state, false);
    CHECK(!std::filesystem::exists(editor.copyOf({})));
    CHECK(!std::filesystem::exists(root / Project::FILE));
}

TEST("the project's unsaved settings are copied too, and Recover brings them back as one step") {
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

    after.seat(8);
    desk.session.save(desk.ec.frame, desk.state);
    after.seat(4);
    after.frameOf(60.0f);
    writeText(root / Project::FILE, R"({"name": "theirs"})");
    desk.session.save(desk.ec.frame, desk.state);
    REQUIRE(desk.state.project.unsaved(project));
    CHECK(std::filesystem::exists(after.copy()));
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!std::filesystem::exists(after.copy()));
}

TEST("a copy that one editor holds is not another's to take or delete until that editor is gone") {
    const std::filesystem::path root = openProject();
    std::filesystem::path copy;
    {
        Editor first(root);
        createEntity(first.desk.ec, EntityKind::Cube, {});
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
        createEntity(second.desk.ec, EntityKind::Cube, {});
        createEntity(second.desk.ec, EntityKind::Cube, {});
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
    Desk& desk = after.desk;
    REQUIRE(after.offered() == after.file);
    desk.session.recover(desk.ec.frame, desk.state, after.file);
    CHECK(desk.scene().entityCount() == 2u);
    CHECK(SceneRecovery::claim(copy).heldElsewhere());
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    CHECK(desk.scene().entityCount() == 1u);
    CHECK(SceneRecovery::claim(copy).heldElsewhere());
}

TEST("of the copies that crashes left of one scene the newest is offered, and Discard and Recover touch that one alone") {
    const std::filesystem::path root = openProject();
    std::filesystem::path first;
    for (int crash = 1; crash <= 3; ++crash) {
        Editor editor(root);
        for (int i = 0; i < crash; ++i) createEntity(editor.desk.ec, EntityKind::Cube, {});
        editor.frameOf(60.0f);
        first = editor.copy();
        const std::filesystem::path made = SceneRecovery::copiesOf(first).front();
        std::filesystem::last_write_time(made, std::filesystem::last_write_time(made) - std::chrono::hours(3 - crash));
    }
    const std::vector<std::filesystem::path> copies = SceneRecovery::copiesOf(first);
    REQUIRE(copies.size() == 3u);
    Editor after(root);
    Desk& desk = after.desk;
    REQUIRE(after.offered() == after.file);
    {
        // As when another editor has taken it since.
        const Vkm::Platform::FileLock taken = SceneRecovery::claim(copies.front());
        REQUIRE(taken.held());
        desk.session.discardRecovery();
        after.recover(after.file);
        CHECK(desk.scene().entityCount() == 0u);
    }
    CHECK(SceneRecovery::copiesOf(first) == copies);
    desk.session.discardRecovery();
    CHECK(SceneRecovery::copiesOf(first) == std::vector<std::filesystem::path>{copies[1], copies[2]});

    for (const uint32_t entities : {2u, 1u}) {
        desk.open(after.file);
        REQUIRE(after.offered() == after.file);
        after.recover(after.file);
        CHECK(desk.scene().entityCount() == entities);
        desk.session.save(desk.ec.frame, desk.state);
    }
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
        createEntity(desk.ec, EntityKind::Cube, {});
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

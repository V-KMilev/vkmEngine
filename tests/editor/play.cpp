// A play session: Play runs the game on the scene as it is, and Stop puts the authored scene back.

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <imgui_impl_glfw.h>

#include "vkm_network/address.h"
#include "vkm_platform/glfw_api.h"
#include "vkm_platform/window/window.h"

#include "actions/asset_actions.h"
#include "actions/clipboard_actions.h"
#include "actions/component_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "base/container/type_values.h"
#include "chrome/editor_system.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame/arrival/scene_change.h"
#include "core/graphics.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/scene.h"
#include "ecs/ui_build.h"
#include "input/input_ownership.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "net/net_session.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "session/project/project_controller.h"
#include "session/world_changes.h"
#include "system/script/behavior.h"
#include "system/script/behavior_system.h"
#include "system/script/game_handles.h"
#include "system/script/module/script_module.h"
#include "system/script/behaviors.h"
#include "ui/editor_keys.h"
#include "undo/component_edit.h"

#include "editor/desk.h"
#include "harness/bare_surface.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/player.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace EditorPlay {

class Ticks : public Vkm::Engine::Behavior<Ticks> {
    public:
        void onFixedUpdate(float) override { ++counted; }
        void onUpdate(float) override      { ++counted; }

    public:
        static inline int counted = 0;
};

} // namespace EditorPlay

VKM_BEHAVIOR(::EditorPlay::Ticks)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;
using namespace Vkm::Platform;
using EditorPlay::Ticks;

namespace {

void moveTo(Desk& desk, EntityId id, const glm::vec3& at) {
    {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position = at;
    }
    desk.state.document.commands.endGesture();
}

void readInPlay(Desk& desk, const std::string& level) {
    FrameContext& ctx = desk.ec.frame;
    ctx.sceneChange.load(level, ctx.scene.epoch());
    ctx.sceneChange.update(ctx);
}

void pressSessionKeys(Pointer& pointer, Desk& desk, const std::vector<ImGuiKey>& keys) {
    desk.state.project.open = true;
    for (const ImGuiKey key : keys) pointer.key(key, true);
    pointer.frame([&] { runSessionKeys(desk.ec, isPressed); });
    for (const ImGuiKey key : keys) pointer.key(key, false);
    pointer.frame([] {});
}

void pressPlayStop(Pointer& pointer, Desk& desk) {
    pressSessionKeys(pointer, desk, {ImGuiMod_Ctrl, ImGuiKey_P});
    // As the editor ends its frame. A Stop that was asked for holds the game until it is done.
    desk.state.shell.changes.pauseGameForChange(desk.ec.frame, desk.state, desk.play);
}

// As EditorSystem does as its frame begins.
void askEditorCursor(Desk& desk) {
    FrameContext& ctx = desk.ec.frame;
    ctx.cursor.host = editorCursorMode(false, desk.play.gameHasCursor(ctx.clock));
}

} // namespace

TEST("Stop puts the scene, its materials and its terrains back as Play found them, with the history and selection") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();

    EntityId crate, ground, made;
    MaterialHandle paint;
    TerrainHandle land;
    std::string authored;
    std::vector<float> heights;
    size_t depth = 0;
    float roughness = 0.0f;
    float fell      = 0.0f;
    bool played = false;
    game.run(40, [&](int frame) {
        Desk& desk = editor.desk();
        Scene& scene = desk.scene();
        ResourceManager& resources = desk.resources();
        if (frame == 1) {
            crate = createEntity(desk.ec, EntityKind::Cube);
            moveTo(desk, crate, {0.0f, 3.0f, 0.0f});
            addComponent(desk.ec, {crate}, Rigidbody{}, "Rigidbody", "Add Rigidbody");
            addComponent(desk.ec, {crate}, Collider{}, "Collider", "Add Collider");
            paint  = forkMaterial(desk.ec, crate, scene.get<Mesh>(crate).material);
            ground = createEntity(desk.ec, EntityKind::Terrain);
            desk.state.document.commands.endGesture();
            desk.state.document.selection.select(crate);
            land      = scene.get<Terrain>(ground).terrain;
            heights   = resources.get(land).heights;
            roughness = resources.get(paint).roughness;
            depth     = desk.state.document.commands.undoDepth();
            authored  = desk.sceneText();
            desk.startPlay();
            played = desk.play.isPlaying();
        }
        if (frame >= 1 && frame < 30) game.clock().requestStep(1);
        if (frame == 10) {
            resources.edit(paint).roughness = 0.95f;
            resources.commit(paint);
            resources.edit(land).heights[0] += 2.0f;
            resources.commit(land);
            moveTo(desk, ground, {0.0f, -1.0f, 0.0f});
            made = createEntity(desk.ec, EntityKind::Sphere);
            desk.state.document.selection.select(crate);
        }
        if (frame == 30) {
            fell = scene.get<Transform>(crate).position.y;
            desk.stop();
        }
    }, 0);

    Desk& desk = editor.desk();
    REQUIRE(played);
    CHECK(fell < 2.5f);
    CHECK(!desk.play.isPlaying());
    CHECK(changes(authored, desk.sceneText()) == "");
    CHECK(!desk.scene().liveAt(made.slot()));
    CHECK(desk.resources().isAlive(paint));
    CHECK(desk.resources().get(paint).roughness == roughness);
    CHECK(desk.resources().get(land).heights == heights);
    CHECK(desk.state.document.selection.active() == crate);
    CHECK(desk.said("The edits made during play were discarded"));

    CHECK(desk.state.document.commands.undoDepth() == depth);
    undo(desk.ec);
    CHECK(!desk.scene().liveAt(ground.slot()));
}

TEST("Stop puts every entity back under the id it had at Play, the selection with it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    // The crate takes a slot that was used before, so its id is past the slot's first generation.
    scene.destroyEntity(scene.createEntity());
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    const EntityId ball  = createEntity(desk.ec, EntityKind::Sphere);
    const EntityId gone  = createEntity(desk.ec, EntityKind::Sphere);
    deleteEntity(scene, desk.state, gone);
    desk.state.document.commands.endGesture();
    desk.state.document.selection.select(ball);
    desk.state.document.selection.add(crate);
    const std::vector<EntityId> atPlay = entityIds(scene);
    REQUIRE(crate.generation() > 0);

    // The game takes the crate's slot for an entity of its own.
    desk.startPlay();
    scene.destroyEntity(crate);
    scene.createEntity();
    desk.stop();

    CHECK(entityIds(scene) == atPlay);
    CHECK(desk.state.document.selection.entities().size() == 2);
    CHECK(desk.state.document.selection.active() == crate);
    CHECK(createEntity(desk.ec, EntityKind::Cube) != gone);
}

TEST("Stop puts back the eye, lock and selection Play found, and the camera looked through, when the game read another world in play") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string level = (openProject() / "level.json").string();
    Scene& scene = desk.scene();
    const EntityId crate  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId ball   = createEntity(desk.ec, EntityKind::Sphere);
    const EntityId camera = createEntity(desk.ec, EntityKind::Camera);
    desk.state.document.selection.select(crate);
    desk.state.document.hiddenInView = {crate};
    bench.view.lookThrough(camera);
    REQUIRE(SceneSerializer::save(scene, desk.resources(), level));

    // The level's ids are numbered afresh, and one of them equals the ball's.
    desk.startPlay();
    readInPlay(desk, level);
    const EntityId rock = scene.liveAt(ball.slot());
    REQUIRE(rock == ball);
    desk.state.document.selection.select(rock);
    desk.state.document.hiddenInView = {rock};
    desk.state.document.lockedInView = {rock};
    bench.view.lookThrough({});
    desk.stop();

    CHECK(desk.state.document.selection.entities() == std::vector<EntityId>{crate});
    CHECK(desk.state.document.hiddenInView == std::vector<EntityId>{crate});
    CHECK(desk.state.document.lockedInView.empty());
    CHECK(bench.view.lookingThrough() == camera);
}

TEST("Stop keeps the eye, lock and selection set in play, and the camera looked through, when the game read no other world") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const EntityId crate  = createEntity(desk.ec, EntityKind::Cube);
    const EntityId ball   = createEntity(desk.ec, EntityKind::Sphere);
    const EntityId camera = createEntity(desk.ec, EntityKind::Camera);
    desk.state.document.selection.select(crate);
    desk.state.document.hiddenInView = {crate};

    desk.startPlay();
    desk.state.document.selection.select(ball);
    desk.state.document.hiddenInView = {ball};
    desk.state.document.lockedInView = {ball};
    bench.view.lookThrough(camera);
    desk.stop();

    CHECK(desk.state.document.selection.entities() == std::vector<EntityId>{ball});
    CHECK(desk.state.document.hiddenInView == std::vector<EntityId>{ball});
    CHECK(desk.state.document.lockedInView == std::vector<EntityId>{ball});
    CHECK(bench.view.lookingThrough() == camera);
}

TEST("a copy taken before Play pastes under its parent after Stop, though the game read another world") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string level = (openProject() / "level.json").string();
    Scene& scene = desk.scene();
    const EntityId holder = createEntity(desk.ec, EntityKind::Empty);
    const EntityId cube   = createEntity(desk.ec, EntityKind::Cube, holder);
    REQUIRE(SceneSerializer::save(scene, desk.resources(), level));
    desk.state.document.selection.select(cube);
    copySelection(desk.ec);

    desk.startPlay();
    readInPlay(desk, level);
    desk.stop();
    paste(desk.ec);
    const EntityId pasted = desk.state.document.selection.active();
    REQUIRE(pasted);
    CHECK(pasted != cube);
    const Hierarchy* link = scene.tryGet<Hierarchy>(pasted);
    REQUIRE(link);
    CHECK(link->parent() == holder);
}

TEST("a copy taken in a world the game read in play pastes at the top level after Stop") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string level = (openProject() / "level.json").string();
    Scene& scene = desk.scene();
    const EntityId holder = createEntity(desk.ec, EntityKind::Empty);
    const EntityId cube   = createEntity(desk.ec, EntityKind::Cube, holder);
    REQUIRE(SceneSerializer::save(scene, desk.resources(), level));

    // Copy under the level's holder, whose id is the same as the authored holder's.
    desk.startPlay();
    readInPlay(desk, level);
    REQUIRE(scene.get<Hierarchy>(scene.liveAt(cube.slot())).parent() == holder);
    desk.state.document.selection.select(scene.liveAt(cube.slot()));
    copySelection(desk.ec);
    desk.stop();
    paste(desk.ec);
    const EntityId pasted = desk.state.document.selection.active();
    REQUIRE(pasted);
    const Hierarchy* link = scene.tryGet<Hierarchy>(pasted);
    CHECK(!(link && link->parent()));
}

TEST("in play, undo reaches only what the session did, and Save is refused") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    const std::string file = (root / Roots::Folder::scenes / "level.json").string();
    {
        Scene empty;
        ResourceManager none;
        REQUIRE(SceneSerializer::save(empty, none, file));
    }
    desk.open(file);
    REQUIRE(desk.state.document.path == file);
    const std::string onDisk = readText(file);

    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    desk.state.document.commands.endGesture();
    moveTo(desk, crate, {1.0f, 0.0f, 0.0f});

    desk.startPlay();
    CHECK(!desk.state.document.commands.canUndo());
    moveTo(desk, crate, {2.0f, 0.0f, 0.0f});
    undo(desk.ec);
    undo(desk.ec);
    CHECK(desk.scene().get<Transform>(crate).position.x == 1.0f);

    desk.state.project.open = true;
    CHECK(!runCommand(desk.ec, EditorCommand::Save));
    CHECK(!runCommand(desk.ec, EditorCommand::SaveAs));
    CHECK(holds(file, onDisk));
    CHECK(!desk.state.shell.requests.consume(Request::SaveSceneAs));

    desk.stop();
    CHECK(desk.state.document.commands.undoDepth() == 2);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!holds(file, onDisk));
    CHECK(!desk.state.document.commands.isDirty());
}

TEST("a game's restart puts the world back as Play found it and plays it again") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    FrameContext& ctx = desk.ec.frame;
    createEntity(desk.ec, EntityKind::Cube);
    const std::string authored = desk.sceneText();
    desk.play.play(ctx, desk.state);
    const EntityId made = createEntity(desk.ec, EntityKind::Sphere);

    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Restart);
    desk.state.shell.changes.resolve(desk.ec, module);
    CHECK(desk.play.isPlaying());
    CHECK(!ctx.clock.isPaused());
    CHECK(!desk.scene().liveAt(made.slot()));
    CHECK(changes(authored, desk.sceneText()) == "");
}

TEST("a game's restart in play keeps what it carries and the player's choices, and Stop drops them") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    FrameContext& ctx = desk.ec.frame;
    bench.behaviors->init(ctx);
    desk.play.play(ctx, desk.state);
    ctx.carried.value<int>() = 7;
    choose(ctx.player, [](PlayerSettings& chosen) { chosen.volume = 0.5f; });

    ScriptModule module;
    desk.state.shell.changes.request(WorldChange::Restart);
    desk.state.shell.changes.resolve(desk.ec, module);
    CHECK(desk.play.isPlaying());
    REQUIRE(ctx.carried.find<int>() != nullptr);
    CHECK(*ctx.carried.find<int>() == 7);
    CHECK(ctx.player.settings().volume == 0.5f);

    desk.stop();
    CHECK(ctx.carried.find<int>() == nullptr);
    CHECK(ctx.player.settings().volume == 1.0f);
    bench.behaviors->shutdown(ctx);
}

TEST("in play, an undo whose entity the game destroyed is skipped, and says so") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    desk.startPlay();
    moveTo(desk, crate, {2.0f, 0.0f, 0.0f});
    desk.scene().destroyEntity(crate);

    undo(desk.ec);
    CHECK(desk.said("'Edit Transform' skipped: its entity is gone"));
    CHECK(countInLog("'Edit Transform' skipped: its entity is gone") == 1);
}

TEST("a session starts on the project's render settings, without the tier Render Settings previewed, and ends with them back") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Graphics&    graphics = desk.ec.frame.graphics;
    PlayerStore& player   = desk.ec.frame.player;
    RenderSettings project;
    project.renderScale = 0.75f;
    graphics.setProject(project);

    player.setQuality(GraphicsPreset::Low);
    desk.startPlay();
    CHECK(!player.settings().graphics.quality);

    RenderSettings dream = graphics.settings();
    dream.renderScale = 0.5f;
    graphics.set(dream);
    player.setQuality(GraphicsPreset::Low);
    desk.stop();
    CHECK(!player.settings().graphics.quality);
    CHECK(graphics.settings().renderScale == 0.75f);
}

TEST("Play and Stop write nothing to the project, so a terrain sculpted and a material tuned stay unsaved") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    const MaterialHandle paint = forkMaterial(desk.ec, crate, scene.get<Mesh>(crate).material);
    const EntityId ground = createEntity(desk.ec, EntityKind::Terrain);
    const TerrainHandle land = scene.get<Terrain>(ground).terrain;
    desk.state.document.commands.endGesture();
    resources.edit(land).heights[0] += 2.0f;
    resources.commit(land);
    resources.edit(paint).roughness = 0.25f;
    resources.commit(paint);
    const std::vector<float> sculpted = resources.get(land).heights;
    const ProjectFiles before = keptFiles(root);

    desk.startPlay();
    desk.stop();

    CHECK(keptFiles(root) == before);
    CHECK(resources.get(land).heights == sculpted);
    CHECK(resources.get(paint).roughness == 0.25f);
    CHECK(desk.state.document.commands.isDirty());
}

TEST("a world the game reads in play leaves the authored one, its assets and its history whole at Stop") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string level = (openProject() / "level.json").string();
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const EntityId crate = createEntity(desk.ec, EntityKind::Cube);
    const MaterialHandle paint = forkMaterial(desk.ec, crate, scene.get<Mesh>(crate).material);
    desk.state.document.commands.endGesture();
    const std::string authored = desk.sceneText();
    const size_t depth = desk.state.document.commands.undoDepth();
    {
        Scene other;
        ResourceManager none;
        REQUIRE(SceneSerializer::save(other, none, level));
    }

    desk.startPlay();
    readInPlay(desk, level);
    REQUIRE(scene.entityCount() == 0);
    desk.stop();

    CHECK(changes(authored, desk.sceneText()) == "");
    CHECK(resources.isAlive(paint));
    CHECK(scene.get<Mesh>(crate).material == paint);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    undo(desk.ec);
    CHECK(scene.get<Mesh>(crate).material != paint);
}

TEST("Eject frees the cursor the game holds and Return gives it back as the game last set it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    CursorAsks& cursor = desk.ec.frame.cursor;
    desk.play.setEjected(true);
    CHECK(!desk.play.isEjected());

    desk.play.play(desk.ec.frame, desk.state);
    cursor.game = CursorMode::Disabled;
    askEditorCursor(desk);
    CHECK(cursor.shown() == CursorMode::Disabled);
    desk.play.setEjected(true);
    askEditorCursor(desk);
    CHECK(desk.play.isEjected());
    CHECK(cursor.shown() == CursorMode::Normal);
    // The game takes the cursor again. The cursor stays free, and the mode the game asked for is kept.
    cursor.game = CursorMode::Hidden;
    askEditorCursor(desk);
    CHECK(cursor.shown() == CursorMode::Normal);
    desk.play.setEjected(false);
    askEditorCursor(desk);
    CHECK(cursor.shown() == CursorMode::Hidden);

    desk.play.setEjected(true);
    desk.stop();
    askEditorCursor(desk);
    CHECK(!desk.play.isEjected());
    CHECK(cursor.game == CursorMode::Normal);
    CHECK(cursor.shown() == CursorMode::Normal);
}

TEST("the editor's Pause frees the cursor the game holds, also when the game's menu had freed it, and Resume gives it back") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    Scene& scene = game.scene();
    const EntityId menu = UI::canvas(scene, "Pause");
    scene.get<UICanvas>(menu).pausesGame = true;
    setHidden(scene, menu, true);

    const std::vector<ImGuiKey> pauseResume = {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiKey_P};
    std::vector<CursorMode> shown;
    game.run(8, [&](int frame) {
        Desk& desk = editor.desk();
        FrameContext& ctx = desk.ec.frame;
        askEditorCursor(desk);
        // What the window shows at the end of the frame.
        shown.push_back(ctx.cursor.shown());
        if (frame == 1) {
            pressPlayStop(pointer, desk);
            GameInput(ctx.input, ctx.cursor).setCursorMode(CursorMode::Disabled);
        }
        if (frame == 2) setHidden(scene, menu, false);
        if (frame == 5) setHidden(scene, menu, true);
        if (frame == 3 || frame == 4 || frame == 6 || frame == 7) pressSessionKeys(pointer, desk, pauseResume);
    }, 0);

    const CursorMode visible = CursorMode::Normal;
    const CursorMode grabbed = CursorMode::Disabled;
    // The game grabs it from frame 2. Its menu frees it in frames 3 and 5, and the editor's Pause in frames 4 and 7.
    CHECK(shown == std::vector<CursorMode>({visible, grabbed, visible, visible, visible, grabbed, visible, grabbed}));
}

TEST("a cursor the game hides, or keeps in the window, stays so under the editor's panels until the game frees it") {
    // GLFW's null platform keeps a window's cursor mode as a desktop does.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    Window window("test", WindowMode::Windowed, std::make_unique<BareSurface>());
    Pointer pointer;
    ImGui_ImplGlfw_InitForOther(window.glfwWindow(), false);
    // The panels have the pointer, as when the game shows no cursor of its own.
    const InputOwnership input = resolveInputOwnership({});

    // A frame as the editor and present() run it, for each mode the game asks.
    std::vector<int> shown;
    for (const CursorMode asked : {CursorMode::Hidden, CursorMode::Hidden, CursorMode::Captured, CursorMode::Captured, CursorMode::Normal, CursorMode::Normal}) {
        setImGuiInput(input, window);
        ImGui_ImplGlfw_NewFrame();
        pointer.frame([] {});
        ImGui::UpdatePlatformWindows();
        window.setCursorMode(asked);
        shown.push_back(glfwGetInputMode(window.glfwWindow(), GLFW_CURSOR));
    }
    ImGui_ImplGlfw_Shutdown();

    const int hidden = GLFW_CURSOR_HIDDEN;
    const int held   = GLFW_CURSOR_CAPTURED;
    const int normal = GLFW_CURSOR_NORMAL;
    CHECK(shown == std::vector<int>({hidden, hidden, held, held, normal, normal}));
}

TEST("Stop takes back the game's time scale and keeps the playbar's speed") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Clock& clock = desk.ec.frame.clock;
    clock.setHostScale(0.5f);
    desk.startPlay();
    clock.setPaused(false);
    clock.setTimeScale(0.25f);
    CHECK(clock.hostScale() == 0.5f);

    desk.stop();
    CHECK(clock.isPaused());
    CHECK(clock.timeScale() == 1.0f);
    CHECK(clock.hostScale() == 0.5f);
}

TEST("the game ticks no more once Stop is pressed, though the editor stops it on its next frame") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;

    int atStop = -1;
    game.run(4, [&](int frame) {
        Desk& desk = editor.desk();
        if (frame == 1) {
            addBehavior<Ticks>(desk.scene(), desk.scene().createEntity());
            pressPlayStop(pointer, desk);
            REQUIRE(desk.play.isPlaying());
        }
        if (frame == 3) {
            REQUIRE(Ticks::counted > 0);
            atStop = Ticks::counted;
            pressPlayStop(pointer, desk);
        }
    }, 0);

    CHECK(!editor.desk().play.isPlaying());
    CHECK(Ticks::counted == atStop);
}

TEST("the game ticks no more once a new scene is asked in play, at once or by the prompt's Save") {
    // Its destructor clears the registered behaviors, so it must outlive both games.
    ScriptModule module;
    for (const bool dirty : {false, true}) {
        Ticks::counted = 0;
        Game game;
        EditorHost& editor = EditorHost::on(game);
        openProject();
        Pointer pointer;

        // A new scene is asked for on frame 3. A dirty scene's prompt is answered on frame 5, while the game runs.
        const int answered = dirty ? 5 : 3;
        int atAsk    = -1;
        int atAnswer = -1;
        game.run(7, [&](int frame) {
            Desk& desk = editor.desk();
            // As EditorSystem does: first carry out what the last frame asked for.
            desk.state.shell.changes.resolve(desk.ec, module);
            if (frame == 1) {
                addBehavior<Ticks>(desk.scene(), desk.scene().createEntity());
                if (dirty) desk.state.document.commands.markChanged();
                pressPlayStop(pointer, desk);
                REQUIRE(desk.play.isPlaying());
            }
            if (frame == 3) {
                atAsk = Ticks::counted;
                desk.state.shell.changes.request(WorldChange::New);
            }
            if (frame == answered) atAnswer = Ticks::counted;
            const bool saving = dirty && frame == answered;
            if (saving) pointer.key(ImGuiKey_Enter, true);
            pointer.frame([&] { desk.drawDialogs(); });
            if (saving) pointer.key(ImGuiKey_Enter, false);
            desk.state.shell.changes.pauseGameForChange(desk.ec.frame, desk.state, desk.play);
        }, 0);

        CHECK(!editor.desk().play.isPlaying());
        CHECK(Ticks::counted == atAnswer);
        if (dirty) CHECK(atAnswer > atAsk);
    }
}

TEST("a project that will not open, asked in play, leaves the game playing, not paused") {
    ScriptModule module;
    Ticks::counted = 0;
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;

    int atAsk = -1;
    game.run(6, [&](int frame) {
        Desk& desk = editor.desk();
        desk.state.shell.changes.resolve(desk.ec, module);
        if (frame == 1) {
            addBehavior<Ticks>(desk.scene(), desk.scene().createEntity());
            pressPlayStop(pointer, desk);
            REQUIRE(desk.play.isPlaying());
        }
        if (frame == 3) {
            atAsk = Ticks::counted;
            // The Recent Projects menu asks for a moved project without checking.
            desk.state.shell.changes.request(WorldChange::OpenProject, (scratch() / "gone").string());
        }
        pointer.frame([&] { desk.drawDialogs(); });
        desk.state.shell.changes.pauseGameForChange(desk.ec.frame, desk.state, desk.play);
    }, 0);

    CHECK(editor.desk().play.isPlaying());
    CHECK(!editor.desk().ec.frame.clock.isPaused());
    CHECK(Ticks::counted > atAsk);
}

TEST("a game in play neither joins nor hosts, as the editor's Play keeps the session offline, and is told so once") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Game"})");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    desk.startPlay();
    NetSession& session = desk.ec.frame.net;
    GameNet net(session, desk.ec.frame.scene);
    // A refused game may ask again in every frame.
    for (int ask = 0; ask < 2; ++ask) {
        CHECK(!net.connect("127.0.0.1"));
        CHECK(!session.serve(0, desk.ec.frame.project.maxPlayers));
    }
    CHECK(net.role() == NetRole::Offline);
    CHECK(session.ending() == NetEnd::OfflineOnly);
    CHECK(countInLog("Cannot host or join") == 1);
}

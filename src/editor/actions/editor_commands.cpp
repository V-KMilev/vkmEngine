#include "actions/editor_commands.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

#include "vkm_platform/input/input_state.h"

#include "actions/clipboard_actions.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/project/roots.h"
#include "project_view.h"
#include "session/play_session.h"
#include "session/asset/file_import.h"
#include "session/scene_session.h"
#include "terrain_tool.h"
#include "view/camera_controller_system.h"
#include "view/view_framing.h"

namespace Vkm::Engine {

namespace {

constexpr float TERRAIN_BRUSH_STEP = 1.25f;  ///< A press of a brush-size key multiplies or divides the radius by this.

enum class KeyScope : uint8_t {
    Editor,    ///< Runs when the editor has the keys.
    Session,   ///< Runs also while the game has the keys and while the editor is hidden.
    Entities,  ///< Does not run while the Console's list has the keys, where Ctrl+C copies a line.
    View,      ///< Does not run while the pointer is over a preview, which frames its own view.
    Tools,     ///< Does not run while the cursor is captured, because the fly camera uses the same letters.
};

enum class KeyRepeat : uint8_t {
    Once,       ///< A press runs the command once.
    WhileHeld,  ///< A held key repeats the command.
};

struct Row {
    EditorCommand             command;
    KeyBind EditorKeybinds::* key;      ///< Null for a command that has no key.
    bool (*can)(const EditorCoreContext& ec);
    void (*run)(EditorCoreContext& ec);               ///< Called only when `can` is true.
    KeyScope                  scope  = KeyScope::Editor;
    KeyRepeat                 repeat = KeyRepeat::Once;
};

bool always(const EditorCoreContext&) { return true; }

bool noWorldOpening(const EditorCoreContext& ec) { return !ec.opening; }

bool haveProject(const EditorCoreContext& ec) { return ec.state.project.open; }

// While a world opens, the old one is still in place but is about to be replaced.
bool haveWorld(const EditorCoreContext& ec) { return haveProject(ec) && !ec.opening; }

bool haveSelection(const EditorCoreContext& ec) {
    const EntityId active = ec.state.document.selection.active();
    return haveWorld(ec) && active && ec.frame.scene.isAlive(active);
}

bool canMoveSelection(const EditorCoreContext& ec) {
    return haveSelection(ec) && ec.frame.scene.has<Transform>(ec.state.document.selection.active());
}

// During play, the scene is the simulation's copy, and a save would write it over the authored file.
bool canSave(const EditorCoreContext& ec) { return haveWorld(ec) && !ec.play.isPlaying(); }

// The reload after a build saves and loads the world, so it cannot run while one opens.
bool canBuild(const EditorCoreContext& ec) { return haveWorld(ec) && !Roots::vkmTool().empty(); }

bool viewMoves(const EditorCoreContext& ec) { return haveWorld(ec) && ec.cameraController.isActive(); }

bool playing(const EditorCoreContext& ec) { return ec.play.isPlaying(); }

bool brushing(const EditorCoreContext& ec) { return terrainToolApplies(ec); }

bool canUndo(const EditorCoreContext& ec) { return !ec.opening && ec.state.document.commands.canUndo(); }

bool canRedo(const EditorCoreContext& ec) { return !ec.opening && ec.state.document.commands.canRedo(); }

void newScene(EditorCoreContext& ec) { ec.state.shell.changes.request(WorldChange::New); }

void save(EditorCoreContext& ec) { ec.session.save(ec.frame, ec.state); }

void saveAs(EditorCoreContext& ec) { ec.session.requestSaveAs(ec.state); }

void openScene(EditorCoreContext& ec) { ec.state.shell.requests.post(Request::OpenScene); }

VkmRun buildRun() { return {{"build", Roots::projectRoot().string()}, {}, {}}; }

void build(EditorCoreContext& ec) { ec.state.shell.requests.post(buildRun()); }

void undo(EditorCoreContext& ec) { EditorActions::undo(ec); }

void redo(EditorCoreContext& ec) { EditorActions::redo(ec); }

void stop(EditorCoreContext& ec) { ec.state.shell.changes.request(WorldChange::Stop); }

void playOrStop(EditorCoreContext& ec) {
    if (ec.play.isPlaying()) stop(ec);
    else                     ec.play.play(ec.frame, ec.state);
}

void pauseOrResume(EditorCoreContext& ec) {
    ec.play.togglePause(ec.frame);
    // The key that paused or resumed the game is not input for the game.
    ec.frame.input.discardPendingEdges();
}

void ejectOrReturn(EditorCoreContext& ec) { ec.play.setEjected(!ec.play.isEjected()); }

// The clock is paused outside a session too, where Step starts one.
bool canStep(const EditorCoreContext& ec) { return haveWorld(ec) && ec.frame.clock.isPaused(); }

void step(EditorCoreContext& ec) { ec.play.step(ec.frame, ec.state); }

void toggleEditor(EditorCoreContext& ec) { ec.state.shell.requests.post(Request::ToggleEditor); }

void toggleHierarchy(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::Hierarchy); }

void toggleInspector(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::Inspector); }

void toggleAssets(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::Assets); }

void toggleRenderSettings(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::RenderSettings); }

void toggleTerrain(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::Terrain); }

void toggleChat(EditorCoreContext& ec) { toggleWindow(ec.state, EditorWindow::Chat); }

void showConsole(EditorCoreContext& ec) { showWindow(ec.state, EditorWindow::Console); }

void openPreferences(EditorCoreContext& ec) { showWindow(ec.state, EditorWindow::Preferences); }

void keysAndMouse(EditorCoreContext& ec) {
    ec.state.shell.requests.post(PreferencesPage::KeysAndMouse);
    showWindow(ec.state, EditorWindow::Preferences);
}

void projectSettings(EditorCoreContext& ec) { showWindow(ec.state, EditorWindow::ProjectSettings); }

void deleteSelection(EditorCoreContext& ec) { EditorActions::deleteSelection(ec.frame.scene, ec.state); }

bool canDeselect(const EditorCoreContext& ec) { return haveSelection(ec) || brushing(ec); }

void deselect(EditorCoreContext& ec) {
    if (brushing(ec)) ec.state.shell.terrainTool.tool = TerrainTool::None;
    else              ec.state.document.selection.clear();
}

void duplicate(EditorCoreContext& ec) { EditorActions::duplicateSelection(ec); }

void copy(EditorCoreContext& ec) { EditorActions::copySelection(ec); }

void cut(EditorCoreContext& ec) { EditorActions::cutSelection(ec); }

bool canPaste(const EditorCoreContext& ec) {
    return haveWorld(ec) && ec.state.shell.entityClipboard != nullptr;
}

void paste(EditorCoreContext& ec) { EditorActions::paste(ec); }

bool canSelectAll(const EditorCoreContext& ec) { return haveWorld(ec) && ec.frame.scene.entityCount() > 0; }

void selectAll(EditorCoreContext& ec) { EditorActions::selectAll(ec.frame.scene, ec.state); }

void alignWithView(EditorCoreContext& ec) { EditorActions::alignWithView(ec); }

bool canAlignView(const EditorCoreContext& ec) { return canMoveSelection(ec) && viewMoves(ec); }

void alignViewToSelected(EditorCoreContext& ec) {
    ViewFraming::viewFromEntity(ec.frame.scene, ec.state.document.selection.active(), ec.cameraController);
}

void dropToGround(EditorCoreContext& ec) { EditorActions::dropToGround(ec); }

void group(EditorCoreContext& ec) { EditorActions::groupSelection(ec.frame.scene, ec.state); }

// During play, physics has moved the entity, and its pose would replace the authored one.
bool canSavePrefab(const EditorCoreContext& ec) { return haveSelection(ec) && !ec.play.isPlaying(); }

void saveAsPrefab(EditorCoreContext& ec) {
    EditorActions::saveAsPrefab(ec, ec.state.document.selection.active());
}

bool canUnparent(const EditorCoreContext& ec) {
    if (!haveWorld(ec)) return false;
    const Scene& scene = ec.frame.scene;
    const std::vector<EntityId>& selected = ec.state.document.selection.entities();
    return std::any_of(selected.begin(), selected.end(), [&](EntityId id) {
        return HierarchyOperations::parentOf(scene, id)
            && !EditorActions::hasSelectedAncestor(scene, ec.state, id);
    });
}

void unparent(EditorCoreContext& ec) {
    EditorActions::reparent(ec, EditorActions::selectedRoots(ec.frame.scene, ec.state), {}, "Unparent");
}

bool canHide(const EditorCoreContext& ec) {
    return haveWorld(ec) && !ec.state.document.selection.entities().empty();
}

void hideSelection(EditorCoreContext& ec) {
    for (const EntityId id : ec.state.document.selection.entities()) {
        if (!isIn(ec.state.document.hiddenInView, id)) ec.state.document.hiddenInView.push_back(id);
    }
}

bool canShowAll(const EditorCoreContext& ec) { return !ec.state.document.hiddenInView.empty(); }

void showAll(EditorCoreContext& ec) { ec.state.document.hiddenInView.clear(); }

void frame(EditorCoreContext& ec) {
    const std::vector<EntityId>& selected = ec.state.document.selection.entities();
    if (selected.empty()) ViewFraming::frameAll(ec.frame, ec.cameraController);
    else                  ViewFraming::frameSelected(ec.frame, selected, ec.cameraController);
}

void toggleOrthographic(EditorCoreContext& ec) {
    ec.cameraController.setOrthographic(!ec.cameraController.isOrthographic());
}

int gridAxes(const HostChrome::Display& display) {
    return (display.gridAxisX ? ProjectView::GRID_X : 0) | (display.gridAxisY ? ProjectView::GRID_Y : 0)
        | (display.gridAxisZ ? ProjectView::GRID_Z : 0);
}

void toggleGrid(EditorCoreContext& ec) {
    HostChrome::Display& display = ec.state.project.display;
    int& hidden = ec.state.project.hiddenGrid;
    const int shown = gridAxes(display);
    const int back  = hidden != 0 ? hidden : gridAxes(editorDisplay());
    hidden            = shown;
    display.gridAxisX = shown == 0 && (back & ProjectView::GRID_X) != 0;
    display.gridAxisY = shown == 0 && (back & ProjectView::GRID_Y) != 0;
    display.gridAxisZ = shown == 0 && (back & ProjectView::GRID_Z) != 0;
}

void selectTool(EditorCoreContext& ec) { ec.state.person.tool = EditorTool::Select; }

void moveTool(EditorCoreContext& ec) { ec.state.person.tool = EditorTool::Translate; }

void rotateTool(EditorCoreContext& ec) { ec.state.person.tool = EditorTool::Rotate; }

void scaleTool(EditorCoreContext& ec) { ec.state.person.tool = EditorTool::Scale; }

void toggleSpace(EditorCoreContext& ec) {
    GizmoMode& mode = ec.state.person.gizmoMode;
    mode = mode == GizmoMode::Local ? GizmoMode::World : GizmoMode::Local;
}

void smallerBrush(EditorCoreContext& ec) { ec.state.shell.terrainTool.radius /= TERRAIN_BRUSH_STEP; }

void largerBrush(EditorCoreContext& ec) { ec.state.shell.terrainTool.radius *= TERRAIN_BRUSH_STEP; }

void newProject(EditorCoreContext& ec) { ec.state.shell.requests.post(NewProject{}); }

void openProject(EditorCoreContext& ec) { ec.state.shell.requests.post(Request::OpenProject); }

bool canClearRecentScenes(const EditorCoreContext& ec) { return !ec.state.project.recentScenes.empty(); }

void clearRecentScenes(EditorCoreContext& ec) { ec.state.project.recentScenes.clear(); }

void packageGame(EditorCoreContext& ec) { ec.state.shell.requests.post(Request::PackageGame); }

void reloadCode(EditorCoreContext& ec) { ec.state.shell.changes.request(WorldChange::ReloadCode); }

// Not the window's close flag, because the frame loop reads that before the editor can ask about unsaved work.
void quit(EditorCoreContext& ec) { ec.state.shell.changes.request(WorldChange::Quit); }

void resetLayout(EditorCoreContext& ec) {
    ec.state.shell.requests.post(Request::ResetLayout);
    ec.state.person.panels = Panels{};
}

void about(EditorCoreContext& ec) { ec.state.shell.requests.post(Request::About); }

void importDroppedFiles(EditorCoreContext& ec) {
    FileImport::importFiles(ec.frame.device.droppedFiles(), ec.state);
}

using Keys = EditorKeybinds;
using C    = EditorCommand;
using S    = KeyScope;
using R    = KeyRepeat;

constexpr Row ROWS[] = {
    {C::NewScene,             &Keys::newScene,             haveWorld,            newScene},
    {C::SaveAs,               &Keys::saveAs,               canSave,              saveAs},
    {C::Save,                 &Keys::save,                 canSave,              save},
    {C::OpenScene,            &Keys::loadScene,            haveWorld,            openScene},
    {C::Build,                &Keys::build,                canBuild,             build},
    {C::Redo,                 &Keys::redo,                 canRedo,              redo,                 S::Editor,   R::WhileHeld},
    {C::Undo,                 &Keys::undo,                 canUndo,              undo,                 S::Editor,   R::WhileHeld},
    {C::PlayStop,             &Keys::playStop,             haveWorld,            playOrStop,           S::Session},
    {C::PauseResume,          &Keys::pauseResume,          playing,              pauseOrResume,        S::Session},
    {C::EjectView,            &Keys::ejectView,            playing,              ejectOrReturn,        S::Session},
    {C::ToggleEditor,         &Keys::toggleEditor,         haveProject,          toggleEditor,         S::Session},
    {C::ToggleHierarchy,      &Keys::toggleHierarchy,      haveProject,          toggleHierarchy},
    {C::ToggleInspector,      &Keys::toggleInspector,      haveProject,          toggleInspector},
    {C::ToggleAssets,         &Keys::toggleAssets,         haveProject,          toggleAssets},
    {C::ToggleRenderSettings, &Keys::toggleRenderSettings, haveProject,          toggleRenderSettings},
    {C::ToggleTerrain,        &Keys::toggleTerrain,        haveProject,          toggleTerrain},
    {C::ToggleChat,           &Keys::toggleChat,           haveProject,          toggleChat},
    {C::ShowConsole,          &Keys::showConsole,          haveProject,          showConsole},
    {C::OpenPreferences,      &Keys::openPreferences,      always,               openPreferences},
    {C::DeleteEntity,         &Keys::deleteEntity,         haveSelection,        deleteSelection},
    {C::Deselect,             &Keys::deselect,             canDeselect,          deselect},
    {C::Duplicate,            &Keys::duplicate,            haveSelection,        duplicate},
    {C::CopyEntity,           &Keys::copyEntity,           haveSelection,        copy,                 S::Entities},
    {C::CutEntity,            &Keys::cutEntity,            haveSelection,        cut,                  S::Entities},
    {C::PasteEntity,          &Keys::pasteEntity,          canPaste,             paste},
    {C::SelectAll,            &Keys::selectAll,            canSelectAll,         selectAll},
    {C::AlignWithView,        &Keys::alignWithView,        canMoveSelection,     alignWithView,        S::View},
    {C::DropToGround,         &Keys::dropToGround,         canMoveSelection,     dropToGround},
    {C::GroupSelection,       &Keys::groupSelection,       haveSelection,        group},
    {C::HideSelection,        &Keys::hideSelection,        canHide,              hideSelection},
    {C::ShowAll,              &Keys::showAll,              canShowAll,           showAll},
    {C::Frame,                &Keys::frame,                viewMoves,            frame,                S::View},
    {C::ToggleOrthographic,   &Keys::toggleOrthographic,   viewMoves,            toggleOrthographic},
    {C::ToggleGrid,           &Keys::toggleGrid,           haveProject,          toggleGrid},
    {C::GizmoSelect,          &Keys::gizmoSelect,          haveProject,          selectTool,           S::Tools},
    {C::GizmoTranslate,       &Keys::gizmoTranslate,       haveProject,          moveTool,             S::Tools},
    {C::GizmoRotate,          &Keys::gizmoRotate,          haveProject,          rotateTool,           S::Tools},
    {C::GizmoScale,           &Keys::gizmoScale,           haveProject,          scaleTool,            S::Tools},
    {C::GizmoToggleSpace,     &Keys::gizmoToggleSpace,     haveProject,          toggleSpace,          S::Tools},
    {C::TerrainBrushSmaller,  &Keys::terrainBrushSmaller,  brushing,             smallerBrush,         S::Tools,    R::WhileHeld},
    {C::TerrainBrushLarger,   &Keys::terrainBrushLarger,   brushing,             largerBrush,          S::Tools,    R::WhileHeld},
    {C::NewProject,           nullptr,                     noWorldOpening,       newProject},
    {C::OpenProject,          nullptr,                     noWorldOpening,       openProject},
    {C::ProjectSettings,      nullptr,                     haveProject,          projectSettings},
    {C::ClearRecentScenes,    nullptr,                     canClearRecentScenes, clearRecentScenes},
    {C::PackageGame,          nullptr,                     canBuild,             packageGame},
    {C::ReloadCode,           nullptr,                     haveWorld,            reloadCode},
    {C::Quit,                 nullptr,                     always,               quit},
    {C::StepPlay,             nullptr,                     canStep,              step},
    {C::StopPlay,             nullptr,                     playing,              stop},
    {C::AlignViewToSelected,  nullptr,                     canAlignView,         alignViewToSelected},
    {C::SaveAsPrefab,         nullptr,                     canSavePrefab,        saveAsPrefab},
    {C::Unparent,             nullptr,                     canUnparent,          unparent},
    {C::ResetLayout,          nullptr,                     haveProject,          resetLayout},
    {C::KeysAndMouse,         nullptr,                     always,               keysAndMouse},
    {C::About,                nullptr,                     always,               about},
    {C::ImportDroppedFiles,   nullptr,                     haveWorld,            importDroppedFiles},
};  ///< In EditorCommand's order.

constexpr bool rowsComplete() {
    if (std::size(ROWS) != static_cast<size_t>(EditorCommand::Count)) return false;
    for (size_t i = 0; i < std::size(ROWS); ++i) {
        if (static_cast<size_t>(ROWS[i].command) != i) return false;
    }
    for (const KeybindEntry& entry : KEYBINDS) {
        size_t rows = 0;
        for (const Row& row : ROWS) rows += row.key == entry.field ? 1 : 0;
        if (rows != 1) return false;
    }
    return true;
}
static_assert(
    rowsComplete(),
    "every EditorCommand has its row in ROWS, in order, and every keybind runs one row"
);

const Row& rowOf(EditorCommand command) { return ROWS[static_cast<size_t>(command)]; }

bool keyIsTheCommands(KeyScope scope, const InputOwnership& input) {
    switch (scope) {
        case KeyScope::Editor:   return input.editorHasKeys();
        case KeyScope::Session:  return input.editorHasSessionKeys();
        case KeyScope::Entities: return input.editorHasKeys() && input.copiesEntities();
        case KeyScope::View:     return input.editorHasKeys() && input.framesScene();
        case KeyScope::Tools:    return input.editorHasKeys() && input.pointer != PointerOwner::Captured;
    }
    return false;
}

void runPressed(EditorCoreContext& ec, KeyPressed pressed, bool session) {
    const EditorKeybinds& keys = ec.state.person.prefs.keybinds;
    KeyBind ran[std::size(ROWS)];
    size_t count = 0;
    for (const Row& row : ROWS) {
        if (!row.key || (row.scope == KeyScope::Session) != session) continue;
        const KeyBind& bind  = keys.*row.key;
        const bool     taken = std::find(ran, ran + count, bind) != ran + count;
        if (!pressed(bind, row.repeat == KeyRepeat::WhileHeld) || taken) continue;
        if (!keyIsTheCommands(row.scope, ec.input) || !row.can(ec)) continue;
        row.run(ec);
        ran[count++] = bind;
    }
}

} // namespace

bool canRun(const EditorCoreContext& ec, EditorCommand command) { return rowOf(command).can(ec); }

bool runCommand(EditorCoreContext& ec, EditorCommand command) {
    const Row& row = rowOf(command);
    if (!row.can(ec)) return false;
    row.run(ec);
    return true;
}

bool buildQuietly(EditorCoreContext& ec) {
    if (!canRun(ec, EditorCommand::Build)) return false;
    VkmRun run = buildRun();
    run.quiet = true;
    ec.state.shell.requests.post(std::move(run));
    return true;
}

KeyBind EditorKeybinds::* keyOf(EditorCommand command) { return rowOf(command).key; }

void runSessionKeys(EditorCoreContext& ec, KeyPressed pressed) {
    runPressed(ec, pressed, true);
}

void runEditorKeys(EditorCoreContext& ec, KeyPressed pressed) {
    runPressed(ec, pressed, false);
}

} // namespace Vkm::Engine

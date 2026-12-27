#pragma once

#include <cstdint>

#include "input/editor_keybinds.h"

namespace Vkm::Engine {

struct EditorCoreContext;

/**
 * @brief What a person can do with a key, a menu item or a button.
 *
 * When two commands have the same key, the first one that can run does.
 */
enum class EditorCommand : uint8_t {
    NewScene,
    SaveAs,
    Save,
    OpenScene,
    Build,
    Redo,
    Undo,
    PlayStop,
    PauseResume,
    EjectView,
    ToggleEditor,
    ToggleHierarchy,
    ToggleInspector,
    ToggleAssets,
    ToggleRenderSettings,
    ToggleTerrain,
    ToggleChat,
    ShowConsole,
    OpenPreferences,
    DeleteEntity,
    Deselect,
    Duplicate,
    CopyEntity,
    CutEntity,
    PasteEntity,
    SelectAll,
    AlignWithView,
    DropToGround,
    GroupSelection,
    HideSelection,
    ShowAll,
    Frame,
    ToggleOrthographic,
    ToggleGrid,
    GizmoSelect,
    GizmoTranslate,
    GizmoRotate,
    GizmoScale,
    GizmoToggleSpace,
    TerrainBrushSmaller,
    TerrainBrushLarger,
    NewProject,
    OpenProject,
    ProjectSettings,
    ClearRecentScenes,
    PackageGame,
    ReloadCode,  ///< Loads the game's module again.
    Quit,        ///< Asks about unsaved work first.
    StepPlay,    ///< Runs one tick of a paused session, or starts a session that is paused after its first tick.
    StopPlay,
    AlignViewToSelected,  ///< Moves the view to the pose of the active entity.
    SaveAsPrefab,         ///< Saves the active entity's subtree as a new prefab.
    Unparent,             ///< Moves what is selected to the top of the scene.
    ResetLayout,          ///< Goes back to the layout of a first launch.
    KeysAndMouse,         ///< Shows that page of Preferences.
    About,
    ImportDroppedFiles,  ///< Imports the files dropped on the window this frame.
    Count
};

/**
 * @brief Whether @p command can run now.
 *
 * @param ec      The frame.
 * @param command The command to check.
 */
bool canRun(const EditorCoreContext& ec, EditorCommand command);

/**
 * @brief Run @p command if it can run now.
 *
 * @param ec      The frame.
 * @param command The command to run.
 * @return Whether it ran.
 */
bool runCommand(EditorCoreContext& ec, EditorCommand command);

/**
 * @brief Build the game's code as EditorCommand::Build does, but quietly (VkmRun::quiet).
 *
 * @param ec The frame.
 * @return Whether it can be built now.
 */
bool buildQuietly(EditorCoreContext& ec);

/**
 * @brief The keybind that runs @p command.
 *
 * @param command The command to look up.
 * @return The field of EditorKeybinds, or null for a command that has no key.
 */
KeyBind EditorKeybinds::* keyOf(EditorCommand command);

/**
 * @brief Run the session commands whose key was pressed.
 *
 * Call it before the editor's frame, also while the editor is hidden.
 *
 * @param ec      The frame.
 * @param pressed Whether a keybind was pressed this frame.
 */
void runSessionKeys(EditorCoreContext& ec, KeyPressed pressed);

/**
 * @brief Run the other commands whose key was pressed.
 *
 * @param ec      The frame.
 * @param pressed Whether a keybind was pressed this frame.
 */
void runEditorKeys(EditorCoreContext& ec, KeyPressed pressed);

} // namespace Vkm::Engine

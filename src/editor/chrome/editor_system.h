#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include <imgui.h>

#include "activity.h"
#include "actions/asset_users.h"
#include "core/system.h"
#include "editor_state.h"
#include "session/project/build_controller.h"
#include "preview/preview_cache.h"
#include "session/play_session.h"
#include "session/scene_session.h"
#include "session/project/reload_watcher.h"
#include "chrome/editor_menu_bar.h"
#include "chrome/dialog/new_project_dialog.h"
#include "chrome/dialog/open_project_dialog.h"
#include "chrome/dialog/unsaved_changes_dialog.h"
#include "chrome/dialog/update_project_dialog.h"
#include "input/input_ownership.h"
#include "overlays/navigation_axes.h"
#include "overlays/gizmo/gizmo_overlay.h"
#include "overlays/viewport_toolbar.h"
#include "overlays/terrain_tool_overlay.h"
#include "panels/console/console_panel.h"
#include "panels/preferences_panel.h"
#include "chrome/start_screen.h"

namespace Vkm::Platform {
class Window;
} // namespace Vkm::Platform

namespace Vkm::Engine {

struct EditorContext;
class AudioSystem;
class BehaviorSystem;
class CameraControllerSystem;
class EditorRenderHooks;
class Scene;
class RenderSystem;
class ScriptModule;
struct ErrorReport;

/**
 * @brief The System that is the editor.
 *
 * It owns the panels, the workspace around them and the editor's state.
 *
 * It runs at the Editor stage, after Render, so its panels read what this frame's systems published.
 */
class EditorSystem : public System {
    public:
        EditorSystem(
            Platform::Window& window,
            CameraControllerSystem& cameraController,
            RenderSystem& renderSystem,
            AudioSystem& audioSystem,
            BehaviorSystem& behaviorSystem,
            ScriptModule& scriptModule
        );
        ~EditorSystem() override;

        EditorSystem(const EditorSystem& other) = delete;
        EditorSystem& operator=(const EditorSystem& other) = delete;

        EditorSystem(EditorSystem && other) = delete;
        EditorSystem& operator=(EditorSystem && other) = delete;

        /**
         * @brief Open the project that the editor was started with, before the first frame.
         *
         * @param ctx The frame context that the project's world is built into.
         */
        void init(FrameContext& ctx) override;

        void update(FrameContext& ctx) override;

        /**
         * @brief Save the settings and shut ImGui down.
         *
         * Not done in the destructor, because both need the window.
         */
        void shutdown(FrameContext& ctx) override;

    private:
        static constexpr int IDLE_FRAMERATE = 15;  ///< The most frames a second while no window of the editor has the focus and no play session runs. The loading screen is not held to it.

    private:
        /**
         * @brief Put together the context that the panels work with this frame.
         *
         * @param ctx The frame.
         * @return The context. drawViewport fills in its viewport rectangle.
         */
        EditorContext makeContext(FrameContext& ctx);

        /**
         * @brief Do what comes before the ImGui frame: the user's settings, the housekeeping (serviceFrame) and the world changes that wait.
         *
         * @param ctx The frame.
         * @return The frame's context. resolveInput sets its input.
         */
        EditorContext beginFrame(FrameContext& ctx);

        /**
         * @brief Apply the theme again when the display's scale or the user's UI Scale has changed.
         *
         * Call it before the ImGui frame begins.
         *
         * @param ctx The frame, for its window.
         */
        void applyUiScaleIfMoved(FrameContext& ctx);

        /**
         * @brief Apply the Preferences: the fly camera's settings, and the window's mode, vsync and limit on the frame rate.
         *
         * A session that plays keeps the window as it is.
         *
         * @param ctx The frame, for its window and its frame pacer.
         */
        void applyPreferences(FrameContext& ctx);

        /**
         * @brief Do the work of each frame that does not concern the UI, such as the cook, a build, new errors and the copy against a crash.
         *
         * @param ec The frame's context.
         */
        void serviceFrame(EditorContext& ec);

        /**
         * @brief Give the window its title (windowTitle) when that has changed.
         *
         * @param ctx The frame, for its window and for the project as it is edited now.
         */
        void syncWindowTitle(FrameContext& ctx);

        /**
         * @brief Whether a loading screen stays in the view, with the editor around it, rather than filling the window.
         *
         * Not while the editor is hidden, nor while the renderer compiles, as ImGui's first frame builds a program that would wait behind them.
         */
        bool coverInView(const FrameContext& ctx) const {
            return m_state.shell.editorVisible && !ctx.readiness.compiling();
        }

        /**
         * @brief Decide who has the pointer and the keys this frame, and set ImGui's own input and the view's camera from that.
         *
         * The cursor's mode is set first, because the decision about the pointer reads it.
         *
         * @param ec The frame's context, whose input this sets.
         */
        void resolveInput(EditorContext& ec);

        /**
         * @brief Collect the facts that decide who has this frame's input.
         *
         * It runs before the ImGui frame begins, so the hovers are over what the last frame drew, which the user saw when they aimed a click.
         *
         * @param ctx The frame.
         * @return The facts, for resolveInputOwnership.
         */
        InputSignals inputSignals(const FrameContext& ctx) const;

        /**
         * @brief Decide whether the splash or the loading screen covers the whole window, the editor not drawn.
         *
         * @param ctx The frame.
         * @return Whether the editor draws nothing this frame. Then no ImGui frame begins.
         */
        bool yieldToCover(FrameContext& ctx);

        /**
         * @brief Draw the editor, shown or hidden, inside the ImGui frame.
         *
         * The keys of the play session and the key that hides the editor come first. They are the way out of a session in which the game has the keyboard.
         *
         * @param ec The frame's context, after resolveInput.
         */
        void drawChrome(EditorContext& ec);

        /**
         * @brief Show or hide the editor's UI when that was requested.
         *
         * Hiding ends the undo step of a drag in progress.
         */
        void showOrHideEditor();

        /**
         * @brief Tell the engine what the editor wants from this frame (HostChrome).
         *
         * @param ec The frame's context, after resolveInput.
         */
        void publishChrome(EditorContext& ec);

        /**
         * @brief Draw the prompts that a world change waits for, and the scene picker.
         *
         * Drawn while the editor is hidden too, or a waiting prompt could not be answered.
         *
         * Save Scene As comes after Unsaved Changes, whose Save may open it to ask for a name.
         *
         * @param ec The frame's context.
         */
        void drawPrompts(EditorContext& ec);

        /**
         * @brief Draw the frame while the editor is hidden: a hint and the toasts over the scene.
         *
         * @param ec The frame's context.
         */
        void drawHidden(EditorContext& ec);

        /**
         * @brief Draw the hint in the corner that names the key that shows the editor again.
         */
        void drawHiddenHint();

        /**
         * @brief Draw the frame while the editor is shown: run its keys, then draw the root window, the panels, the toasts and the floating windows.
         *
         * @param ec The frame's context.
         */
        void drawShown(EditorContext& ec);

        /**
         * @brief Draw the root window, which fills the main window.
         *
         * @param ec The frame's context.
         * @return Whether the workspace was drawn. The panels dock into it.
         */
        bool drawRootWindow(EditorContext& ec);

        /**
         * @brief Draw the content of the root window: the top bar, the dialogs that its menus open, and the workspace, or the start screen when no project is open.
         *
         * @param ec The frame's context.
         * @return Whether the workspace was drawn.
         */
        bool drawRootContent(EditorContext& ec);

        /**
         * @brief Import the files that were dropped on the window this frame.
         *
         * When that cannot run, a toast says why.
         *
         * @param ec The frame's context, whose input device holds the files.
         */
        void importDroppedFiles(EditorContext& ec);

        /**
         * @brief Draw the workspace: the dockspace that the panels dock into, and the status bar under it.
         *
         * @param ec The frame's context.
         */
        void drawWorkspace(EditorContext& ec);

        /**
         * @brief Draw the panels, which the user can dock and float.
         *
         * Call it after the root window has ended.
         *
         * @param ec      The frame's context.
         * @param forward The window to bring to the front this frame, if any (showWindow).
         */
        void drawPanels(EditorContext& ec, std::optional<EditorWindow> forward);

        /**
         * @brief Draw the asset window, and open a tab in it for an asset that was requested.
         *
         * @param ec      The frame's context.
         * @param forward The window to bring to the front. It becomes the asset window when a requested tab opens.
         */
        void drawAssetWindow(EditorContext& ec, std::optional<EditorWindow>& forward);

        /**
         * @brief Draw the Render Settings panel while it is shown.
         *
         * While it is hidden, end the preview of a quality tier.
         *
         * @param ec      The frame's context.
         * @param padding The panel's padding, in screen pixels.
         * @param forward The window to bring to the front this frame, if any.
         */
        void drawRenderSettings(EditorContext& ec, ImVec2 padding, std::optional<EditorWindow> forward);

        /**
         * @brief Draw the panels of the bottom row: Assets, Animation and the Console.
         *
         * They are shown and hidden together.
         *
         * @param ec      The frame's context.
         * @param padding The panels' padding, in screen pixels.
         * @param forward The window to bring to the front this frame, if any.
         */
        void drawBottomRow(EditorContext& ec, ImVec2 padding, std::optional<EditorWindow> forward);

        /**
         * @brief Give the view the focus once.
         *
         * Else the focus would go to the window created last when one closes, and the Console's tab would come to the front.
         */
        void leadFocusWithView();

        /**
         * @brief Draw the Viewport window: tell the engine where its rectangle is, and draw the overlays over the scene.
         *
         * HostChrome gets the rectangle in framebuffer pixels, and @p ec in screen pixels.
         *
         * @param ec The frame's context, whose viewport rectangle this fills in.
         */
        void drawViewport(EditorContext& ec);

        /**
         * @brief Draw what lies over the scene in the view, and handle a click that picks an entity.
         *
         * @param ec The frame's context, after its viewport rectangle is filled in. This sets its viewportHead.
         */
        void drawViewOverlays(EditorContext& ec);

        /**
         * @brief Draw the toasts at the top of the view, under its notices, or at the top of the window when no view was drawn.
         *
         * @param ec The frame's context.
         */
        void drawToasts(EditorContext& ec);

        /// Draw the output of a build in a window of its own while there is no workspace.
        void drawRunWindow();

        /**
         * @brief Draw the floating windows: Preferences and Project Settings.
         *
         * @param ec      The frame's context.
         * @param forward The window to bring to the front this frame, if any.
         */
        void drawFloatingWindows(EditorContext& ec, std::optional<EditorWindow> forward);

        /**
         * @brief End the editor's frame, after every panel has been drawn: end the undo step of a gesture that is over, and pause a running game while a world change waits.
         *
         * @param ec The frame's context.
         */
        void endFrame(EditorContext& ec);

    private:
        CameraControllerSystem& m_cameraController;
        RenderSystem&           m_renderSystem;
        EditorRenderHooks&      m_hooks;
        AudioSystem&            m_audioSystem;
        ScriptModule&           m_scriptModule;

        PreviewCache m_previews;
        AssetUsers   m_assetUsers;

        unsigned long long m_lastErrorTotal = 0;  ///< The error log's total when it was last read. Only newer errors become toasts.

        float           m_appliedUiScale = 1.0f;  ///< The display's scale times the user's UI Scale, when the theme was last applied.

        std::string m_title;  ///< The window's title, as syncWindowTitle last wrote it.

        float m_fittedWidth = 0.0f;  ///< The dockspace's width when fitSides last ran.
        float m_fittedScale = 0.0f;  ///< The design scale when fitSides last ran.

        Activity m_activity;  ///< The work in the background, which the status bar shows.

        bool m_viewportHovered = false;  ///< Whether the pointer was over the scene when it was last drawn.
        bool m_consoleKeys     = false;  ///< Whether the Console's list had the keys when it was last drawn.
        bool m_bindingAction   = false;  ///< Whether Project Settings waited for a key when it was last drawn.
        bool m_previewHovered  = false;  ///< Whether a preview had the pointer when it was last drawn.
        bool m_viewLeads       = false;  ///< Whether leadFocusWithView has run.

        PlaySession     m_play;
        SceneSession    m_session;
        ReloadWatcher   m_scripts;
        BuildController m_build;
        EditorMenuBar   m_menuBar;

        // These belong to no project. The windows of the open project are in ProjectView::windows.
        NewProjectDialog     m_newProject;
        OpenProjectDialog    m_openProject;
        UpdateProjectDialog  m_updateProject;
        UnsavedChangesDialog m_unsavedChanges;
        ConsolePanel         m_console;
        PreferencesPanel     m_preferences;

        EditorState        m_state;
        NavigationAxes     m_navigationAxes;
        GizmoOverlay       m_gizmoOverlay;
        TerrainToolOverlay m_terrainTool;
        ViewportToolbar    m_viewportToolbar;
        StartScreen        m_startScreen;  ///< Drawn while no project is open.
};

/**
 * @brief The title of the editor's window.
 *
 * @param state  Holds the scene's path and what is unsaved.
 * @param edited The session's project (FrameContext::project).
 * @return The project's name, the scene's file and the engine's name, with a mark while there are unsaved changes. The engine's name alone while no project is open.
 */
std::string windowTitle(const EditorState& state, const Project& edited);

/// What the toast of an error says: what failed, a file of the project named from the project's root, and what happened.
std::string errorToast(const ErrorReport& error);

/**
 * @brief Set ImGui's input flags for the frame, before its NewFrame.
 *
 * A captured cursor belongs to the fly camera or the game, so a click never reaches a panel, and neither do the game's keys. A cursor that is not Normal is theirs too, so ImGui sets neither its mode nor its shape. In fullscreen, a panel outside the main window would take the focus, and the fullscreen window would leave the screen.
 *
 * @param input  Who has the pointer and the keys in this frame.
 * @param window The editor's window, as the last frame left it.
 */
void setImGuiInput(const InputOwnership& input, const Platform::Window& window);

} // namespace Vkm::Engine

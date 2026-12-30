#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/reflect/reflect.h"
#include "core/host_chrome.h"
#include "debug/draw/debug_category.h"
#include "io/project/project.h"
#include "session/asset/editor_cook.h"
#include "view/editor_viewpoint.h"

namespace Vkm::Engine {

struct ProjectWindows;

/**
 * @brief Which kinds of markers and shapes the viewport draws (View > Show).
 *
 * The editor's view starts with every kind, and the game's own view with none.
 */
struct GizmoVisibility {
    std::vector<DebugCategory> hidden;
    std::vector<DebugCategory> overGame;
};

/// The display of a project opened for the first time: the lit picture with the grid's X and Z axes.
inline HostChrome::Display editorDisplay() {
    HostChrome::Display display;
    display.gridAxisX = true;
    display.gridAxisZ = true;
    return display;
}

/**
 * @brief The editor's display, without the grid while the game has the view.
 *
 * @param chosen      The editor's display.
 * @param gameHasView InputOwnership::gameHasViewport().
 * @return The display to draw this frame.
 */
inline HostChrome::Display displayedView(HostChrome::Display chosen, bool gameHasView) {
    if (gameHasView) {
        chosen.gridAxisX = false;
        chosen.gridAxisY = false;
        chosen.gridAxisZ = false;
    }
    return chosen;
}

/**
 * @brief The open project as the editor holds it: project.json as saved, and how the person left the editor in this project.
 *
 * All of it ends when the project closes.
 */
struct ProjectView {
    // The bits of hiddenGrid.
    static constexpr int GRID_X = 1;
    static constexpr int GRID_Y = 2;
    static constexpr int GRID_Z = 4;

    bool    open   = false;  ///< False on the start screen.
    bool    codeIn = true;   ///< False when the last build of the game's code could not be loaded.
    Project saved;           ///< project.json as last read or written.

    uint64_t fileHash = 0;  ///< The hash of that project.json.

    HostChrome::Display display    = editorDisplay();  ///< View > Shading and the grid's axes.
    int                 hiddenGrid = 0;                ///< The grid's axes that the grid key hid, to bring back, as GRID_X, GRID_Y and GRID_Z bits. 0 when it hid none.
    GizmoVisibility     gizmos;

    std::vector<std::string>               recentScenes;  ///< Absolute paths, most recent first.
    std::map<std::string, EditorViewpoint> sceneViews;    ///< The last viewpoint in each scene, by the scene's path relative to the project.

    std::unique_ptr<EditorCook> cook = std::make_unique<EditorCook>();  ///< Imports and cooks the project's files, off the frame. Never null.

    std::optional<std::string> recoveryOffer;  ///< The file of the scene whose crash copy is offered. Empty for a scene without a file, and none when nothing is offered.

    std::shared_ptr<ProjectWindows> windows;  ///< Null until the UI first draws (ProjectWindows::of).

    /**
     * @brief Whether the project's settings have edits that project.json does not.
     *
     * @param edited The session's project (FrameContext::project).
     */
    bool unsaved(const Project& edited) const { return edited != saved; }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::GizmoVisibility)
    VKM_F(hidden, "The kinds that the person turned off in the editor's view")
    VKM_F(overGame, "The kinds that the person turned on while the game had the view")
VKM_REFLECT_END()

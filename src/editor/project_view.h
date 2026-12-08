#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/reflect/reflect.h"
#include "core/host_chrome.h"
#include "io/project/project.h"
#include "session/asset/editor_cook.h"
#include "view/editor_viewpoint.h"

namespace Vkm::Engine {

struct ProjectWindows;

/// Which kinds of markers and shapes the viewport draws (View > Show).
struct GizmoVisibility {
    bool lights    = true;
    bool cameras   = true;
    bool audio     = true;
    bool acoustics = false;
    bool probes    = true;
    bool effects   = true;
    bool colliders = false;
    bool contacts  = false;
    bool bounds    = false;
    bool skeletons = false;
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
    bool    open = false;  ///< False on the start screen.
    Project saved;         ///< project.json as last read or written.

    uint64_t fileHash = 0;  ///< The hash of that project.json.

    HostChrome::Display display = editorDisplay();  ///< View > Shading and the grid's axes.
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
    VKM_F(lights)
    VKM_F(cameras)
    VKM_F(audio)
    VKM_F(acoustics)
    VKM_F(probes)
    VKM_F(effects)
    VKM_F(colliders)
    VKM_F(contacts)
    VKM_F(bounds)
    VKM_F(skeletons)
VKM_REFLECT_END()

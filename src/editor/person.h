#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "preferences.h"

namespace Vkm::Engine {

inline constexpr size_t MAX_RECENT_ENTRIES = 8;  ///< The most recent scenes kept, and the most recent projects.
inline constexpr size_t RECENT_CREATED     = 3;  ///< How many of the things Create made last are kept.

/// What a drag in the viewport does.
enum class EditorTool {
    Select,
    Translate,
    Rotate,
    Scale,
    Count
};

/**
 * @brief Whether the gizmo's handles follow the model's axes or the world's.
 *
 * The Scale tool's always follow the model's.
 */
enum class GizmoMode {
    Local,
    World,
    Count
};

/**
 * @brief Which windows show.
 *
 * Change them through showWindow() and toggleWindow().
 */
struct Panels {
    bool showHierarchy       = true;
    bool showInspector       = true;
    bool showAssets          = true;
    bool showTerrain         = false;
    bool showRenderSettings  = false;
    bool showChat            = false;
    bool showPreferences     = false;
    bool showProjectSettings = false;
};

/**
 * @brief What follows the person into every project (EditorSettings::loadUser).
 */
struct Person {
    Preferences prefs;

    Panels     panels;
    EditorTool tool      = EditorTool::Translate;
    GizmoMode  gizmoMode = GizmoMode::Local;

    std::vector<std::string> recentProjects;  ///< The projects' roots, most recent first.
    std::vector<std::string> recentCreated;   ///< Labels of Create's rows, newest first.
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::EditorTool, "Select", "Translate", "Rotate", "Scale")
VKM_ENUM_NAMES(::Vkm::Engine::GizmoMode, "Local", "World")

VKM_REFLECT_BEGIN(::Vkm::Engine::Panels)
    VKM_F(showHierarchy)
    VKM_F(showInspector)
    VKM_F(showAssets, "The bottom row: Assets, Animation and the Console")
    VKM_F(showTerrain, "The Terrain window, docked with the Inspector")
    VKM_F(showRenderSettings, "Render Settings, docked with the Inspector")
    VKM_F(showChat, "The AI Chat, docked with the Inspector")
    VKM_F(showPreferences, "Preferences, floating")
    VKM_F(showProjectSettings, "Project Settings, floating; drawn only while a project is open")
VKM_REFLECT_END()

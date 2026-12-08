#pragma once

#include <cstdint>

namespace Vkm::Engine {

/// The windows that showWindow() can bring forward.
enum class EditorWindow : uint8_t {
    Hierarchy,
    Inspector,
    Terrain,
    RenderSettings,
    Assets,
    Animation,
    Console,
    AssetWindow,
    Preferences,
    ProjectSettings,
    Count
};

// ImGui's layout file finds a window by its name.
inline constexpr const char* HIERARCHY_WINDOW        = "Hierarchy";
inline constexpr const char* VIEWPORT_WINDOW         = "Viewport";
inline constexpr const char* INSPECTOR_WINDOW        = "Inspector";
inline constexpr const char* TERRAIN_WINDOW          = "Terrain";
inline constexpr const char* RENDER_SETTINGS_WINDOW  = "Render Settings";
inline constexpr const char* ASSETS_WINDOW           = "Assets";
inline constexpr const char* ANIMATION_WINDOW        = "Animation";
inline constexpr const char* CONSOLE_WINDOW          = "###Console";  ///< Only the window's id. The title before it counts the errors (`Console (2)###Console`).
inline constexpr const char* PREFERENCES_WINDOW      = "Preferences";
inline constexpr const char* PROJECT_SETTINGS_WINDOW = "Project Settings";

} // namespace Vkm::Engine

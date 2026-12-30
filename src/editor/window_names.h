#pragma once

#include <cstdint>

namespace Vkm::Engine {

/// The windows that showWindow() can bring forward.
enum class EditorWindow : uint8_t {
    Hierarchy,
    Inspector,
    Terrain,
    RenderSettings,
    Chat,
    Assets,
    Animation,
    Console,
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
inline constexpr const char* CHAT_WINDOW             = "AI Chat";
inline constexpr const char* ASSETS_WINDOW           = "Assets";
inline constexpr const char* ANIMATION_WINDOW        = "Animation";
inline constexpr const char* CONSOLE_WINDOW          = "###Console";  ///< Only the window's id. The title before it counts the errors (`Console (2)###Console`).
inline constexpr const char* PREFERENCES_WINDOW      = "Preferences";
inline constexpr const char* PROJECT_SETTINGS_WINDOW = "Project Settings";

/// The name that ImGui finds @p window by.
inline const char* windowName(EditorWindow window) {
    switch (window) {
        case EditorWindow::Hierarchy:       return HIERARCHY_WINDOW;
        case EditorWindow::Inspector:       return INSPECTOR_WINDOW;
        case EditorWindow::Terrain:         return TERRAIN_WINDOW;
        case EditorWindow::RenderSettings:  return RENDER_SETTINGS_WINDOW;
        case EditorWindow::Chat:            return CHAT_WINDOW;
        case EditorWindow::Assets:          return ASSETS_WINDOW;
        case EditorWindow::Animation:       return ANIMATION_WINDOW;
        case EditorWindow::Console:         return CONSOLE_WINDOW;
        case EditorWindow::Preferences:     return PREFERENCES_WINDOW;
        case EditorWindow::ProjectSettings:
        case EditorWindow::Count:           break;
    }
    return PROJECT_SETTINGS_WINDOW;
}

} // namespace Vkm::Engine

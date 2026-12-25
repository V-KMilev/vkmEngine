#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "document.h"
#include "ecs/entity.h"
#include "person.h"
#include "project_view.h"
#include "shell.h"
#include "window_names.h"

namespace Vkm::Engine {

struct Project;

/**
 * @brief The editor's state, in four parts with a lifetime each (docs/editor/inside.md, "The editor's state").
 */
struct EditorState {
    Person      person;    ///< What follows the person into every project.
    ProjectView project;   ///< The open project as this person left it.
    Document    document;  ///< The open world: its file, its history and what is marked in it.
    Shell       shell;     ///< What lives as long as this run of the editor.
};

/**
 * @brief Whether Save has anything to write, in the scene or in the project's settings.
 *
 * @param state  Holds the world's history and the project as saved.
 * @param edited The session's project (FrameContext::project).
 */
inline bool unsaved(const EditorState& state, const Project& edited) {
    return state.document.commands.isDirty() || state.project.unsaved(edited);
}

/**
 * @brief The flag that says whether @p window shows.
 *
 * Assets, Animation and the Console share one.
 *
 * @param panels The person's flags.
 * @param window The window to look up.
 * @return The flag, or null for the asset window, which has none.
 */
inline bool* shownFlag(Panels& panels, EditorWindow window) {
    switch (window) {
        case EditorWindow::Hierarchy:       return &panels.showHierarchy;
        case EditorWindow::Inspector:       return &panels.showInspector;
        case EditorWindow::Terrain:         return &panels.showTerrain;
        case EditorWindow::RenderSettings:  return &panels.showRenderSettings;
        case EditorWindow::Assets:          return &panels.showAssets;
        case EditorWindow::Animation:       return &panels.showAssets;
        case EditorWindow::Console:         return &panels.showAssets;
        case EditorWindow::Preferences:     return &panels.showPreferences;
        case EditorWindow::ProjectSettings: return &panels.showProjectSettings;
        case EditorWindow::AssetWindow:     return nullptr;
        case EditorWindow::Count:           break;
    }
    return nullptr;
}

/**
 * @brief Show @p window and bring it to the front.
 *
 * @param state  Takes the window's flag and the request.
 * @param window The window to show.
 */
inline void showWindow(EditorState& state, EditorWindow window) {
    if (bool* shown = shownFlag(state.person.panels, window)) *shown = true;
    state.shell.requests.post(window);
}

/**
 * @brief Hide @p window if it shows in front, else show it and bring it forward.
 *
 * @param state  Takes the window's flag and the request.
 * @param window One without a flag is left alone.
 */
inline void toggleWindow(EditorState& state, EditorWindow window) {
    bool* shown = shownFlag(state.person.panels, window);
    if (!shown) return;
    const bool behind = state.shell.behind.test(static_cast<size_t>(window));
    if (*shown && !behind) *shown = false;
    else                   showWindow(state, window);
}

/**
 * @brief Bring the Console forward with @p view open.
 *
 * @param state Takes the window's flag and the two requests.
 * @param view  What the Console shows.
 */
inline void showConsole(EditorState& state, ConsoleView view) {
    state.shell.requests.post(view);
    showWindow(state, EditorWindow::Console);
}

/**
 * @brief Show the Terrain window with @p terrain as the one it edits.
 *
 * @param state   Takes the terrain, the window's flag and the request.
 * @param terrain An entity with a Terrain, or null to keep the one being edited.
 */
inline void openTerrain(EditorState& state, EntityId terrain) {
    if (terrain) state.document.terrainTarget = terrain;
    showWindow(state, EditorWindow::Terrain);
}

/**
 * @brief Whether @p set holds @p element itself.
 *
 * @param set     Document::hiddenInView, Document::lockedInView or a list of GizmoVisibility.
 * @param element The entity or the kind to look for.
 * @return False when it holds only an ancestor of an entity.
 */
template<typename T>
bool isIn(const std::vector<T>& set, T element) {
    return std::find(set.begin(), set.end(), element) != set.end();
}

/**
 * @brief Put @p element in @p set, or take it out if it is there.
 *
 * @param set     A list that isIn() reads.
 * @param element The entity or the kind.
 */
template<typename T>
void toggleIn(std::vector<T>& set, T element) {
    const auto at = std::find(set.begin(), set.end(), element);
    if (at == set.end()) set.push_back(element);
    else                 set.erase(at);
}

/**
 * @brief Move @p value to the front of @p mru, which then holds it once.
 *
 * @param mru   The list, most recent first.
 * @param value The path or name.
 * @param keep  The most values the list may hold.
 */
inline void pushRecent(
    std::vector<std::string>& mru,
    const std::string& value,
    size_t keep = MAX_RECENT_ENTRIES
) {
    mru.erase(std::remove(mru.begin(), mru.end(), value), mru.end());
    mru.insert(mru.begin(), value);
    if (mru.size() > keep) mru.resize(keep);
}

} // namespace Vkm::Engine

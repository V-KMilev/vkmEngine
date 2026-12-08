#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Vkm::Engine {

struct EditorCoreContext;
struct EditorState;
struct Project;
class ScriptModule;

/// The open project. Open one through WorldChanges, which asks about unsaved changes first.
namespace ProjectController {

inline constexpr const char* SAVED_BY = "File > Save writes these into project.json, with the scene.";  ///< Said in Project Settings and in Render Settings.

/// At Startup, no project is not an error.
enum class OpenKind : uint8_t { Startup, Requested };

/**
 * @brief Open the project at @p projectRoot. A folder without a project, or with one made for another engine release (ProjectToUpdate), is refused before anything is closed.
 *
 * The order matters: the old project's settings are written, its world is closed, the paths change, the new settings, fonts and module are loaded, and the entry scene opens.
 *
 * @param ec           The frame.
 * @param scriptModule Loads the project's gameplay module.
 * @param projectRoot  The project's folder, or any path inside it.
 * @param kind         Startup or Requested.
 * @return False when the project was refused.
 */
bool open(EditorCoreContext& ec, ScriptModule& scriptModule, const std::string& projectRoot, OpenKind kind);

/**
 * @brief Apply the edited project to the session (openProject). A previewed quality tier stays over it.
 *
 * @param ec          The frame, which holds the edited project.
 * @param fontsEdited Whether to load the fonts again.
 */
void apply(EditorCoreContext& ec, bool fontsEdited);

/**
 * @brief Write project.json when the project has edits that the file does not hold.
 *
 * @param edited The session's project.
 * @param state  Records the save, or shows a toast when it fails.
 * @return Whether the file holds the edits. Also true when there were none.
 */
bool save(const Project& edited, EditorState& state);

/**
 * @brief The folder that new projects go into: beside the last opened project that is not the engine's own, or else a folder in Platform::userDocumentsDir.
 *
 * @param recentProjects The newest first.
 * @return The folder, which may not exist yet. Empty when the system names no documents folder.
 */
std::filesystem::path projectsFolder(const std::vector<std::string>& recentProjects);

} // namespace ProjectController

} // namespace Vkm::Engine

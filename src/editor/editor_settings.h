#pragma once

#include <filesystem>
#include <string>

namespace Vkm::Engine {

struct EditorState;
struct Person;
struct ProjectView;

/**
 * @brief Reads and writes the files the editor keeps for the person, in folder(): one for the person, and one for each of their projects.
 *
 * A file that is missing or has another version leaves the defaults.
 */
namespace EditorSettings {

/**
 * @brief The folder of this person's editor files, made by the first call.
 *
 * @return The folder. Empty when there is none or it cannot be made, and then nothing is kept.
 */
std::filesystem::path folder();

/// The file of ImGui's dock layout, or empty when folder() is.
std::filesystem::path layoutFile();

/// The folder where each open editor that lets AI agents in leaves a file, by which `vkm mcp` finds it (AgentDoor), or empty when folder() is.
std::filesystem::path agentDoors();

/// The folder of the files that Chat starts Claude Code with, which go when it ends, or empty when folder() is.
std::filesystem::path agentStarts();

/// The folder of the crash copies (SceneRecovery), or empty when folder() is.
std::filesystem::path recoveryFolder();

/**
 * @brief Read the open project's file.
 *
 * @param view Takes the fields the file has.
 * @return False when the file is missing, is not valid or has another version.
 */
bool load(ProjectView& view);

/**
 * @brief Write the open project's file and the person's.
 *
 * Call it only while a project is open.
 *
 * @param state Its ProjectView and its Person are written.
 * @return False when either file could not be written.
 */
bool save(const EditorState& state);

/**
 * @brief Read the person's file.
 *
 * @param person Takes the fields the file has.
 */
void loadUser(Person& person);

/**
 * @brief Write only the person's file.
 *
 * @param person The values to write.
 * @return False when the file could not be written.
 */
bool saveUser(const Person& person);

/**
 * @brief The name of the file kept for @p place, a hash of its absolute path.
 *
 * @param place A project or a scene, absolute or relative to the working directory.
 * @return Sixteen hex digits and ".json".
 */
std::string fileFor(const std::filesystem::path& place);

/**
 * @brief The file kept for the project at @p projectRoot, whether it is open or not.
 *
 * @param projectRoot The project's directory.
 * @return The JSON file, or empty when folder() is.
 */
std::filesystem::path pathFor(const std::filesystem::path& projectRoot);

} // namespace EditorSettings

} // namespace Vkm::Engine

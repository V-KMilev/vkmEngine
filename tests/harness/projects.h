#pragma once

// The projects a test opens, and the engine's own files.

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Vkm::Engine {
struct MeshAsset;
}

namespace Vkm::Test {

/**
 * @brief Create a project in the test's scratch folder and make it the open one, as a host does.
 *
 * @param name The project folder's name in UTF-8.
 * @return Its path. It holds an empty `scenes` and an empty `prefabs`.
 */
std::filesystem::path openProject(const std::string& name = "project");

/**
 * @brief Make @p root the open project without its gameplay module.
 *
 * No behavior is registered, so its files' behaviors are never taken for test behaviors of the same name.
 *
 * @param root The project's folder: an example, a template, or one of testProjects().
 */
void openTreeProject(const std::filesystem::path& root);

/// The projects in @p folder, sorted by path.
std::vector<std::filesystem::path> projectsIn(const std::filesystem::path& folder);

/// A project's files: the bytes by the path from the project's root, separated by `/`.
using ProjectFiles = std::map<std::string, std::string>;

/// Every file of the project at @p root but those in the folders that the tools make (Roots::PROJECT_FOLDERS).
ProjectFiles keptFiles(const std::filesystem::path& root);

/**
 * @brief Read one of the engine's shapes from the engine's cooked folder.
 *
 * The test fails here when it is not there.
 *
 * @param file One of EngineShapes.
 * @return The whole mesh, as cooked.
 */
Engine::MeshAsset engineShape(const std::string& file);

/// The engine's own tree, where the shaders are.
std::filesystem::path engineDir();

/// Whether this build is the engine tree's primary one, the only one that tools/vkm runs.
bool isPrimaryTree();

/**
 * @brief The folder of the projects that the tests read.
 *
 * A test names no example, because an example is free to change. Only those that test an example's own rules do (tests/play/).
 */
std::filesystem::path testProjects();

} // namespace Vkm::Test

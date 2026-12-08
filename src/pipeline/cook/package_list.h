#pragma once

#include <filesystem>

namespace Vkm::Engine {

class AssetFolder;
struct Project;

namespace Cook {

struct CookedGame;

/**
 * @brief The path of the package list of @p folder, which says which files of the folder a package takes.
 *
 * The list is JSON: `{"files": {"<to>": "<from>"}, "cook": {"<to>": "<from>"}}`. Every `<to>` is a path in the package's copy of the folder. In `files`, `<from>` is a path from the folder's root, and in `cook` from the folder of the list.
 */
std::filesystem::path packageListFile(const AssetFolder& folder);

/**
 * @brief Write the package list of the open project: project.json, the scenes, prefabs and cooked files of @p game, the icon, and a table with only the rows of @p game.
 *
 * @return False when a file could not be written, which is logged.
 */
bool writeGameList(const Project& project, const CookedGame& game);

/**
 * @brief Write the package list of the engine's folder, with what a game reads and nothing that only the editor reads.
 *
 * @return False when a row is not in the engine's table, a file is not in its folder, or a file could not be written. The log says which.
 */
bool writeEngineList(const AssetFolder& engine);

} // namespace Cook

} // namespace Vkm::Engine

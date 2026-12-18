#pragma once

#include <filesystem>
#include <optional>
#include <vector>

#include "io/asset/asset_folder.h"

namespace Vkm::Engine {

struct Project;

namespace Cook {

/**
 * @brief What a game reads from its project, as the cook found it.
 */
struct CookedGame {
    std::vector<std::filesystem::path> scenes;   ///< Every scene that the game can open, sorted. The entry scene comes first when it is not in scenes/.
    std::vector<std::filesystem::path> prefabs;  ///< Every prefab, sorted.
    std::vector<TableRow>              rows;     ///< The row of every asset that these and project.json use, sorted by name and use.
};

/**
 * @brief Cook everything that the open project's game can read: what its scenes, its prefabs and project.json name.
 *
 * A world that loads with something missing counts as failed (Loader::notingFailures), and so does one whose asset changes before its row is taken. The cook goes on after a failure, so that one run shows all of them.
 *
 * @param project The open project, from its project.json.
 * @return What the game reads. Empty when something failed, which is logged, or when the process was asked to stop.
 */
std::optional<CookedGame> cookGame(const Project& project);

} // namespace Cook

} // namespace Vkm::Engine

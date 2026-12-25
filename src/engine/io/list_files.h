#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace Vkm::Engine {

/// How deep a walk through a folder goes.
enum class Walk : uint8_t {
    Folder,  ///< Without the folders below it.
    Tree,    ///< With every folder below it.
};

/**
 * @brief List every regular file in @p dir, sorted.
 *
 * A file or a folder whose name is not UTF-8 is left out, with everything in it, and logged once. JSON cannot hold such a name.
 *
 * @param dir  One that does not exist gives an empty list.
 * @param walk How deep the walk goes.
 * @return The paths, each starting with @p dir. None, after logging why, when a folder could not be read.
 */
std::optional<std::vector<std::filesystem::path>> listFiles(const std::filesystem::path& dir, Walk walk);

/**
 * @brief List every folder in @p dir, sorted.
 *
 * What listFiles() leaves out for its name is left out here too.
 *
 * @param dir  One that does not exist gives an empty list.
 * @param walk How deep the walk goes.
 * @return The paths, each starting with @p dir. None, after logging why, when a folder could not be read.
 */
std::optional<std::vector<std::filesystem::path>> listFolders(const std::filesystem::path& dir, Walk walk);

} // namespace Vkm::Engine

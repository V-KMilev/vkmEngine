#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Vkm::Engine {

class AssetSet;
class ResourceManager;
struct FileLeft;

/**
 * @brief Write each terrain whose `.terrain` file differs or is not there.
 *
 * A file that was changed outside is not written over (fileStateOf).
 *
 * @param resources The terrains.
 * @param only      As for writeAssets().
 * @param left      Gets each file that was not written over.
 * @return False when a file could not be written.
 */
bool writeTerrainFiles(ResourceManager& resources, const AssetSet* only, std::vector<FileLeft>& left);

/**
 * @brief Write each terrain that differs from its `.terrain` file into @p dir, for a crash copy.
 *
 * The project's files are not changed.
 *
 * @param resources The terrains.
 * @param dir       Each file goes here, at its terrain's name.
 * @param unsaved   Gets the name and the Resource::cooked of each terrain that differs, even when its copy could not be written.
 * @return False when one could not be written.
 */
bool writeTerrainCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
);

/**
 * @brief Give the terrain @p name the values that writeTerrainCopies() wrote.
 *
 * Handles to it stay valid, and it is loaded first when it is not there.
 *
 * @param resources The terrains.
 * @param name      Its name, which is its file's path from the project's root.
 * @param copy      The file that writeTerrainCopies() wrote for it.
 * @return False when the copy cannot be read or the project has no such file. The log says why, and the terrain is not changed.
 */
bool readTerrainCopy(ResourceManager& resources, const std::string& name, const std::filesystem::path& copy);

} // namespace Vkm::Engine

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
 * @brief Write each material whose `.material` file differs or is not there.
 *
 * A file that was changed outside is not written over (fileStateOf), and a model's own materials are never written.
 *
 * @param resources The materials.
 * @param only      As for writeAssets().
 * @param left      Gets each file that was not written over.
 * @return False when a file could not be written.
 */
bool writeMaterialFiles(ResourceManager& resources, const AssetSet* only, std::vector<FileLeft>& left);

/**
 * @brief Write each material that differs from its `.material` file into @p dir, for a crash copy.
 *
 * The project's files are not changed.
 *
 * @param resources The materials.
 * @param dir       Each file goes here, at its material's name.
 * @param unsaved   Gets the name and the Resource::cooked of each material that differs, even when its copy could not be written.
 * @return False when one could not be written.
 */
bool writeMaterialCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
);

/**
 * @brief Give the material @p name the values that writeMaterialCopies() wrote.
 *
 * Handles to it stay valid, and it is loaded first when it is not there.
 *
 * @param resources The materials.
 * @param name      Its name, which is its file's path from the project's root.
 * @param copy      The file that writeMaterialCopies() wrote for it.
 * @return False when the copy cannot be read or the project has no such file. The log says why, and the material is not changed.
 */
bool readMaterialCopy(ResourceManager& resources, const std::string& name, const std::filesystem::path& copy);

} // namespace Vkm::Engine

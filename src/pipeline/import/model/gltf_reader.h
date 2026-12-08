#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "import/model/source_model.h"

namespace Vkm::Engine::ModelReaders {

/**
 * @brief Read a glTF or GLB file with cgltf.
 *
 * @param path The file.
 * @param ref  The name of the file in the log.
 * @return The model; null when it cannot be read, which is logged.
 */
std::unique_ptr<SourceModel> parseGltf(const std::string& path, const std::string& ref);

/**
 * @brief The files beside a .gltf or a .glb that it needs, for filesNamedBy().
 *
 * What is inside the file is not listed.
 *
 * @param path The file.
 * @param which Whether its images are in the list.
 * @return The path of each file, where the parser would look for it, in the order of the glTF. Empty when the glTF cannot be parsed.
 */
std::vector<std::filesystem::path> filesNamedByGltf(const std::filesystem::path& path, ModelFiles which);

} // namespace Vkm::Engine::ModelReaders

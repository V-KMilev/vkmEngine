#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "import/model/source_model.h"

namespace Vkm::Engine::ModelReaders {

/**
 * @brief Read an FBX or OBJ file with ufbx.
 *
 * @param path The file.
 * @param ref  The name of the file in the log.
 * @return The model; null when it cannot be read, which is logged.
 */
std::unique_ptr<SourceModel> parseUfbx(const std::string& path, const std::string& ref);

/**
 * @brief The files beside an FBX or OBJ that it needs, for filesNamedBy().
 *
 * @param path The file.
 * @param which Whether its images are in the list.
 * @return The path of each file, where ufbx or the import looks for it. An image inside the model file is not listed.
 */
std::vector<std::filesystem::path> filesNamedByUfbx(const std::filesystem::path& path, ModelFiles which);

} // namespace Vkm::Engine::ModelReaders

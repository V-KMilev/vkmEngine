#pragma once

#include <filesystem>

#include <nlohmann/json.hpp>

namespace Vkm::Engine {

/**
 * @brief Read one of a project's own files as JSON, such as its settings or a save.
 *
 * @param path Under Roots::playerRoot.
 * @return The document. An empty object when there is no file yet and, with a warning, when the file holds no JSON object.
 */
nlohmann::json readOwnFile(const std::filesystem::path& path);

/**
 * @brief Write @p doc to one of a project's own files, as a whole or not at all.
 *
 * @param path Under Roots::playerRoot. Missing folders are created.
 * @param doc  Its numbers are tidied (tidyNumbers).
 * @return False, after logging why, when it could not be written. The old file then stays.
 */
bool writeOwnFile(const std::filesystem::path& path, nlohmann::json doc);

} // namespace Vkm::Engine

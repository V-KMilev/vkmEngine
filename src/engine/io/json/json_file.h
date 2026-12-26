#pragma once

#include <filesystem>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine {

/**
 * @brief Parse JSON text.
 *
 * Every caller shares this one compiled parser, which JSON's library would otherwise compile in each file that parses.
 *
 * @param text The text.
 * @return The document.
 * @throws nlohmann::json::parse_error What is wrong with @p text, and where.
 */
nlohmann::json parseJson(std::string_view text);

/**
 * @brief Read a JSON file.
 *
 * @param path The file.
 * @param out  Receives the document. Unchanged when the read fails.
 * @param what What the document is, for the log.
 * @return False, after logging why, when the file cannot be opened or parsed.
 */
bool readJsonFile(const std::filesystem::path& path, nlohmann::json& out, const char* what);

/**
 * @brief Read the object in a JSON file that people edit too, before a write replaces it.
 *
 * @param path The file.
 * @param out  Receives the object, which is empty when there is no file.
 * @param what What the document is, for the log.
 * @return False, after logging why, when the file does not hold an object. Then do not write it, because that would wipe what a person can mend.
 */
bool readForWrite(const std::filesystem::path& path, nlohmann::json& out, const char* what);

/**
 * @brief Whether this build can read the layout version of @p doc.
 *
 * @param doc    A scene or a prefab.
 * @param newest The version this build writes.
 * @param what   What the document is, for the log.
 * @param source The file it came from, for the log.
 * @return False, after logging why, when the version is missing or no whole number from 1 to @p newest.
 */
bool readsFormatVersion(const nlohmann::json& doc, int newest, const char* what, const char* source);

/**
 * @brief Prepare the numbers of @p doc for a file.
 *
 * One that is not finite becomes 0 and is logged, and every float gets its shortest decimal form.
 *
 * @param doc  Changed in place.
 * @param what What the document is, for the log.
 */
void tidyNumbers(nlohmann::json& doc, const char* what);

/**
 * @brief Write @p doc to @p path as a whole, or leave the old file.
 *
 * Missing folders are created. The file is then on its way to the disk (WholeFileWrite::flushBehind).
 *
 * @param path The file.
 * @param doc  Its numbers are tidied (tidyNumbers).
 * @param what What the document is, for the log.
 * @return False, after logging why, when it could not be written.
 */
bool writeJsonFile(const std::filesystem::path& path, nlohmann::json& doc, const char* what);

/**
 * @brief Write what a tool can make again, such as the table of the assets, as a whole or not at all.
 *
 * A file that already has this content is not touched. A new one is not sent to the disk at once, as writeJsonFile() does.
 *
 * @param path As for writeJsonFile().
 * @param doc  As for writeJsonFile().
 * @param what As for writeJsonFile().
 * @return As for writeJsonFile().
 */
bool writeJsonFileIfChanged(const std::filesystem::path& path, nlohmann::json& doc, const char* what);

} // namespace Vkm::Engine

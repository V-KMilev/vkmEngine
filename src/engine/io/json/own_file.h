#pragma once

#include <filesystem>

#include <nlohmann/json.hpp>

#include "base/reflect/reflect.h"
#include "io/json/reflect_json.h"

namespace Vkm::Engine {

/**
 * @brief Read one of a project's own files as JSON, such as its settings or a save.
 *
 * A file that holds no JSON object is renamed to its own name with `.damaged` at the end, over an earlier one, so that the next write does not wipe what it held.
 *
 * @param path Under Roots::playerRoot.
 * @return The document. An empty object when there is no file yet and, with a warning, when the file holds no JSON object.
 */
nlohmann::json readOwnFile(const std::filesystem::path& path);

/**
 * @brief Write @p doc to one of a project's own files, as a whole or not at all.
 *
 * The file is there when this returns. A worker then has the disk take it (Platform::flushToDisk), so a power cut a moment later leaves it whole.
 *
 * @param path Under Roots::playerRoot. Missing folders are created.
 * @param doc  Its numbers are tidied (tidyNumbers).
 * @return False, after logging why, when it could not be written. The old file then stays.
 */
bool writeOwnFile(const std::filesystem::path& path, nlohmann::json doc);

/**
 * @brief Read a struct with a reflect block from one of a project's own files, such as a save.
 *
 * @param path As for the JSON form.
 * @return The fields that the file holds, and the defaults of the rest. A field that does not read keeps its default, with a warning, so a file that is missing, old or damaged never throws.
 */
template<typename T>
T readOwnFile(const std::filesystem::path& path) {
    static_assert(Reflect::IS_REFLECTED<T>, "T needs its reflect block before readOwnFile<T>");
    T record{};
    ReflectJson::fromJson(readOwnFile(path), record, path.string());
    return record;
}

/**
 * @brief Write a struct with a reflect block to one of a project's own files, such as a save.
 *
 * @param path   As for the JSON form.
 * @param record Written by the names of its fields, as readOwnFile<T>() reads it.
 * @return As for the JSON form.
 */
template<typename T>
bool writeOwnFile(const std::filesystem::path& path, const T& record) {
    static_assert(Reflect::IS_REFLECTED<T>, "the record needs its reflect block before writeOwnFile");
    return writeOwnFile(path, ReflectJson::toJson(record));
}

} // namespace Vkm::Engine

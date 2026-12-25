#pragma once

#include <string>
#include <vector>

namespace Vkm::Engine {

class EditorCook;
class ResourceManager;
struct Project;

/// The files of the project's assets: what names a file, and how to move or delete one so that every name of it stays correct.
namespace AssetFiles {

/**
 * @brief The files of the project that name another file or one of its parts.
 */
struct Namers {
    std::vector<std::string> files;   ///< Scenes, prefabs, `.material`, `.terrain`, `.import` and `project.json`.
    std::vector<std::string> models;  ///< Models with the picture in a material, as they were last cooked. The editor cannot write a model's file.
    std::vector<std::string> code;    ///< Code that contains its path. A move does not change it.
    std::vector<std::string> unread;  ///< Files that did not read, so that they may name it too. Each is logged.
};

/**
 * @brief The result of a move or a delete.
 */
struct Outcome {
    std::string              refused;    ///< Why nothing was done, for the user. Empty when it was done.
    std::vector<std::string> unwritten;  ///< The files that may still name the old one, because they could not be read or written. Each is logged.
    std::vector<std::string> code;       ///< Code that contains the old path. A move does not change it.
};

/**
 * @brief Find every file of the project that names @p file.
 *
 * Only the files on disk and the open project are read, so the caller must look through the open world.
 *
 * @param file    Relative to the project's root.
 * @param project The open project, whose edits the next save writes.
 * @return Their names, sorted and relative to the project's root.
 */
Namers namersOf(const std::string& file, const Project& project);

/**
 * @brief Where a rename goes, or why it is not possible.
 */
struct Target {
    std::string name;     ///< Empty when the rename is not possible.
    std::string refused;  ///< The reason, for the user. Empty when the rename is possible.
};

/**
 * @brief Where a rename of @p from to the typed text goes.
 *
 * A file name alone keeps the folder, the extension must stay the same, and Windows must take every name in it (Roots::pathOf()).
 *
 * @param from  The file's name now.
 * @param typed A name, or a path from the project's root, with or without the extension.
 * @return The new name, or the reason.
 */
Target targetOf(const std::string& from, const std::string& typed);

/**
 * @brief Move a file with its settings file, and put the new name in every project file that names it.
 *
 * Its loaded assets keep their handles.
 *
 * A model is cooked again in the background. The move is refused when `project.json` or a model names the file, or when a model would leave behind the files that it needs beside it.
 *
 * @param from      The file's name now.
 * @param to        Its new name.
 * @param project   The open project.
 * @param resources Holds the file's loaded assets.
 * @param cook      Cooks a model again.
 * @return The result.
 */
Outcome move(
    const std::string& from,
    const std::string& to,
    const Project& project,
    ResourceManager& resources,
    EditorCook& cook
);

/**
 * @brief Delete a file with its settings file and its loaded assets.
 *
 * Refused while any file of the project names it, or may name it because it does not read. The caller must check that nothing loaded uses it.
 *
 * @param file      The file's name.
 * @param project   The open project.
 * @param resources Holds the file's loaded assets.
 * @return The result.
 */
Outcome remove(const std::string& file, const Project& project, ResourceManager& resources);

/// Whether @p name is the name of @p file or of one of its parts ("file:part").
bool isOf(const std::string& name, const std::string& file);

/// Give a file and its parts the new name in a text of JSON.
void renameIn(std::string& json, const std::string& from, const std::string& to);

} // namespace AssetFiles

} // namespace Vkm::Engine

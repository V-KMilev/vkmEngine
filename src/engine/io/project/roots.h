#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Vkm::Engine {

/**
 * @brief Where the engine, the open project and a player keep their files.
 *
 * docs/io/using.md, "Who owns a path", says what goes where.
 */
namespace Roots {

/**
 * @brief The engine's own folder, with its shaders and its assets.
 *
 * It is read-only.
 *
 * @return Absolute, from engine.json. Empty when there is none beside this program.
 */
std::filesystem::path engineRoot();

/**
 * @brief The folder of the engine's cooked files and their table (AssetFolder::engine).
 *
 * @return Absolute, from engine.json. Empty when the engine has no cooked files, as a shipping engine.
 */
std::filesystem::path engineCooked();

/**
 * @brief In the engine's folder.
 *
 * Each backend has a folder of its own in it (shaderPath).
 */
inline constexpr std::string_view SHADERS_FOLDER = "shaders";

/**
 * @brief The folder in a backend's shaders for those that only the editor uses.
 *
 * No package carries it.
 */
inline constexpr std::string_view EDITOR_PROGRAMS = "editor";

/**
 * @brief The folder of the project templates that `vkm new` copies.
 *
 * @return Absolute, from engine.json. Empty when there are none, as in a packaged game.
 */
std::filesystem::path templates();

/**
 * @brief The folder of the engine's example projects.
 *
 * @return Absolute, from engine.json. Empty when there are none.
 */
std::filesystem::path examples();

/**
 * @brief The game's server, with which a game hosts from its own menu (NetSession::host).
 *
 * @return Absolute, from engine.json's hosts. Empty when it names none, as in a game packaged without its server.
 */
std::filesystem::path serverProgram();

/**
 * @brief The `vkm` launcher of this engine.
 *
 * @return Absolute, from engine.json. Empty when there is none, as in a packaged game.
 */
std::filesystem::path vkmTool();

/**
 * @brief Set the root of the open project.
 *
 * A path that was built from the old root does not change.
 *
 * @param path The directory that contains project.json, or empty for no project.
 */
void setProjectRoot(const std::filesystem::path& path);

/**
 * @brief The root of the open project.
 *
 * @return Absolute. Empty while no project is open.
 */
std::filesystem::path projectRoot();

/**
 * @brief The folder of the game, when this program is a packaged game.
 *
 * @return Absolute. Empty for every other program.
 */
std::filesystem::path packagedGame();

/**
 * @brief A title as the name of a file or a folder, on Windows as on Linux.
 *
 * @param title E.g. Project::name.
 * @return @p title without `< > : " / \ | ? *` and control characters, with no dot or space at its ends, and with a `_` before a name that Windows keeps for a device, such as `Con`. Empty when nothing is left.
 */
std::string fileNameOf(const std::string& title);

/**
 * @brief A typed path whose every part has a name that both Windows and Linux take.
 *
 * @param typed A name, or folders and a name.
 * @return Relative, each part as fileNameOf() has it. The parts that it leaves empty are left out, among them `..` and a root.
 */
std::filesystem::path pathOf(const std::string& typed);

/**
 * @brief Where a game keeps its player's files, in the system's folder for settings.
 *
 * The first write creates it.
 *
 * @param game Usually the game's Project::playerFolderOrName(). fileNameOf() makes the folder's name of it.
 * @return Absolute. Empty when the system has no such folder or @p game gives no folder name.
 */
std::filesystem::path playerRoot(const std::string& game);

/**
 * @brief The path of one file in a game's playerRoot().
 *
 * @param game As for playerRoot().
 * @param name E.g. "progress.json".
 * @return Absolute. Empty when playerRoot() is, and a write to it is then refused and logged.
 */
std::filesystem::path playerFile(const std::string& game, std::string_view name);

/**
 * @brief Where a game's logs go, in the system's folder for state.
 *
 * The first write creates it.
 *
 * @param game As for playerRoot().
 * @return Absolute. Empty when the system has no such folder or @p game gives no folder name.
 */
std::filesystem::path playerLogs(const std::string& game);

/**
 * @brief Whether this program is a packaged game, which writes nothing into its own folder.
 */
inline bool isPackagedGame() { return !packagedGame().empty(); }

/**
 * @brief Turn a path stored in a file of the project into one that can be opened.
 *
 * @param path Relative to the project's root, or absolute.
 * @return Absolute. Empty when @p path is relative and no project is open.
 */
std::filesystem::path resolveProjectPath(const std::string& path);

/**
 * @brief The same for a project that need not be open.
 *
 * @param root The folder of the project.
 * @param path As stored in that project.json.
 * @return Absolute, with the platform's separators. Empty when @p path is relative and @p root is empty.
 */
std::filesystem::path resolveProjectPath(const std::filesystem::path& root, const std::string& path);

/**
 * @brief The form in which a file stores a path, and by which an asset is named.
 *
 * @param path A file or a folder.
 * @return Relative to the project's root when it is inside the project, else as given. The separators are always '/'.
 */
std::string toProjectRelative(const std::string& path);

/**
 * @brief What is left of a path from a folder it is in.
 *
 * A folder has as many paths as links lead to it, and any of them does.
 *
 * @param path   Absolute. The file need not exist.
 * @param folder Absolute.
 * @return "." for the folder itself. Empty when @p path is not in it.
 */
std::filesystem::path below(const std::filesystem::path& path, const std::filesystem::path& folder);

/**
 * @brief The folders of a project: the name of the function, the name of the folder, and whether the tools create it.
 *
 * `vkm clean` deletes those, and `tools/generated.txt` lists them in this order.
 */
#define VKM_PROJECT_FOLDERS(ROW)    \
    ROW(assets,  "assets",  false)  \
    ROW(scenes,  "scenes",  false)  \
    ROW(prefabs, "prefabs", false)  \
    ROW(sources, "src",     false)  \
    ROW(build,   "build",   true)   \
    ROW(bin,     "bin",     true)   \
    ROW(cooked,  "cooked",  true)   \
    ROW(logs,    "logs",    true)   \
    ROW(dist,    "dist",    true)

/// One row of VKM_PROJECT_FOLDERS.
struct ProjectFolder {
    std::string_view role;  ///< The name of its function, and its key in `vkm_cook --describe`.
    std::string_view name;
    bool             made;  ///< Whether the tools create it, and `vkm clean` deletes it.
};

/// Every row of VKM_PROJECT_FOLDERS, in its order.
inline constexpr ProjectFolder PROJECT_FOLDERS[] = {
#define VKM_PROJECT_FOLDER_ROW(accessor, folder, isMade) {#accessor, folder, isMade},
    VKM_PROJECT_FOLDERS(VKM_PROJECT_FOLDER_ROW)
#undef VKM_PROJECT_FOLDER_ROW
};

/**
 * @brief Each folder's name under that of its function, such as Folder::logs.
 *
 * For paths in a project that is not the open one.
 */
namespace Folder {
#define VKM_PROJECT_FOLDER_NAME(accessor, folder, isMade) inline constexpr std::string_view accessor = folder;
VKM_PROJECT_FOLDERS(VKM_PROJECT_FOLDER_NAME)
#undef VKM_PROJECT_FOLDER_NAME
} // namespace Folder

/**
 * @brief The path of a folder in the open project.
 *
 * @param name One of Folder.
 * @return Absolute. Empty while no project is open.
 */
inline std::filesystem::path projectFolder(std::string_view name) {
    const std::filesystem::path root = projectRoot();
    return root.empty() ? root : root / name;
}

// assets(), scenes() and so on: the path of each folder in the open project, empty while none is open.
#define VKM_PROJECT_FOLDER_ACCESSOR(accessor, folder, isMade) \
    inline std::filesystem::path accessor() { return projectFolder(Folder::accessor); }
VKM_PROJECT_FOLDERS(VKM_PROJECT_FOLDER_ACCESSOR)
#undef VKM_PROJECT_FOLDER_ACCESSOR

/**
 * @brief The path of the open project's gameplay module.
 *
 * A build tree keeps the modules of the engine's own projects beside its programs.
 *
 * @return The path. Empty while no project is open.
 */
std::filesystem::path gameplayModule();

/**
 * @brief The stamp file that a build writes beside @p module once it is linked.
 *
 * Watch it, and a reload sees only a complete module.
 *
 * @param module The path of a gameplay module.
 * @return The path of the stamp file.
 */
std::filesystem::path moduleStamp(const std::filesystem::path& module);

// The folders in assets() where the editor puts new files.
inline constexpr std::string_view MODELS_FOLDER    = "models";     ///< Each model gets a folder of its own in it.
inline constexpr std::string_view TEXTURES_FOLDER  = "textures";
inline constexpr std::string_view SOUNDS_FOLDER    = "audio";
inline constexpr std::string_view FONTS_FOLDER     = "fonts";
inline constexpr std::string_view MATERIALS_FOLDER = "materials";
inline constexpr std::string_view TERRAINS_FOLDER  = "terrain";

} // namespace Roots

} // namespace Vkm::Engine

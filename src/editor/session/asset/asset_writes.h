#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Vkm::Engine {

class AssetSet;
class Resource;
class ResourceManager;
struct EditorState;

/// How an asset compares with its file.
enum class FileState : uint8_t {
    Same,            ///< The asset has nothing to save.
    Behind,          ///< The asset has changed. The file is as last read or saved, or is not there.
    ChangedOutside,  ///< Both the asset and the file have changed. No save writes over the file.
    Unreadable,      ///< As ChangedOutside, and the file cannot be read.
};

/// A file that a save did not write over.
struct FileLeft {
    std::string name;
    FileState   state = FileState::ChangedOutside;
};

/// The result of writing a scene's assets.
struct AssetWrites {
    bool                  terrains  = false;  ///< False when a terrain could not be written.
    bool                  materials = false;  ///< False when a material could not be written.
    std::vector<FileLeft> left;

    /**
     * @brief What was not written, as text that follows "but" in a message.
     *
     * Empty when nothing was missed.
     */
    std::string missed() const;
};

/**
 * @brief Whether the file of a material or a terrain still has the bytes that were last read or saved.
 *
 * @param name   The asset's name, which is its file.
 * @param cooked Its Resource::cooked.
 * @return False also when it was never read or saved, and when there is no file.
 */
bool fileIsAsRead(const std::string& name, uint64_t cooked);

/**
 * @brief The hash of a file's bytes.
 *
 * @param path Any path.
 * @return The hash. 0 when there is no file or it cannot be read.
 */
uint64_t hashNow(const std::filesystem::path& path);

/**
 * @brief Whether a save may write the scene's file, a prefab's or project.json.
 *
 * One that was changed outside the editor since it read it is refused once, with a toast that says what writes over it.
 *
 * @param path   The file.
 * @param known  Its hashNow() as last read or saved, 0 for a file the editor has not read.
 * @param action Completes the toast's text "<action> again to write over it".
 * @param state  Gets the toast, and remembers the refusal until the file may be written (Document::refusedFiles).
 */
bool mayWriteOver(const std::filesystem::path& path, uint64_t known, const char* action, EditorState& state);

/**
 * @brief How @p asset compares with its file.
 *
 * Ask this before the file is written.
 *
 * @param asset A terrain or a material with a file of its own.
 * @param same  Whether the file holds the asset's values. None when the file is not there or cannot be read.
 * @return The state. A save writes the file only for Behind.
 */
FileState fileStateOf(const Resource& asset, std::optional<bool> same);

/**
 * @brief Write each `.terrain` and `.material` file whose asset has changed, and cook it.
 *
 * A file that was changed outside is not written over. When one fails, the others are still written.
 *
 * @param resources The assets.
 * @param only      The assets to write, or null for all.
 * @return What was written and what was not.
 */
AssetWrites writeAssets(ResourceManager& resources, const AssetSet* only = nullptr);

/**
 * @brief Write each changed terrain and material into @p dir, for a crash copy.
 *
 * Files there of assets without changes are deleted last, so a crash in between loses nothing.
 *
 * @param resources The assets.
 * @param dir       From SceneRecovery::terrainsOf.
 * @param unsaved   Gets the name and the Resource::cooked of each changed asset.
 * @return True for a kind whose files were all written.
 */
AssetWrites writeAssetCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
);

/**
 * @brief Give each asset that has a copy in @p dir but no file in the project that copy as its file.
 *
 * Call it before the crash copy loads, because the scene finds the asset only as a file.
 *
 * @param dir Where writeAssetCopies() wrote them.
 */
void placeNewAssets(const std::filesystem::path& dir);

/**
 * @brief Give each terrain and material the values that writeAssetCopies() wrote into @p dir.
 *
 * An asset that the scene does not use is loaded first.
 *
 * @param resources The assets that were loaded with the crash copy.
 * @param dir       From SceneRecovery::terrainsOf.
 * @return How many could not be brought back. The log names them.
 */
size_t readAssetCopies(ResourceManager& resources, const std::filesystem::path& dir);

} // namespace Vkm::Engine

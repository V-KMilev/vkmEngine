#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief Copies of a scene's unsaved changes, so that a crash does not lose them.
 *
 * A copy is deleted only when its changes were saved or the user gave them up.
 */
namespace SceneRecovery {

inline constexpr float INTERVAL = 60.0f;  ///< Between two copies of a scene with unsaved changes, in seconds.

/// What a copy was made from, kept in a file beside it.
struct Source {
    std::string                     scene;         ///< The scene's file, as Roots::toProjectRelative() gives it.
    uint64_t                        fileHash = 0;  ///< Document::fileHash.
    std::map<std::string, uint64_t> assets;        ///< Resource::cooked of each asset that has a copy, by name.
};

/**
 * @brief The path of the first copy for the scene at @p scenePath.
 *
 * Another one of it has a number.
 *
 * @param dir         The folder of the copies.
 * @param projectRoot It names the copy of a scene that was never saved.
 * @param scenePath   The scene's file. Empty for one that was never saved.
 * @return The path. The file may not exist.
 */
std::filesystem::path pathFor(
    const std::filesystem::path& dir,
    const std::filesystem::path& projectRoot,
    const std::string& scenePath
);

/**
 * @brief The path for a new copy, which no copy has.
 *
 * @param first From pathFor().
 * @return The path.
 */
std::filesystem::path freePath(const std::filesystem::path& first);

/**
 * @brief The copies of one scene.
 *
 * @param first From pathFor().
 * @return Their paths, the newest first.
 */
std::vector<std::filesystem::path> copiesOf(const std::filesystem::path& first);

/**
 * @brief The folder beside @p copy for the scene's unsaved terrains and materials (writeAssetCopies).
 *
 * @param copy The copy.
 * @return The folder. It may not exist.
 */
std::filesystem::path terrainsOf(const std::filesystem::path& copy);

/**
 * @brief Whether there is a copy that differs from the project's files, in the scene or in one of its assets.
 *
 * @param copy      The copy.
 * @param scenePath The scene's file. Empty for one that was never saved.
 * @return True when there is a copy to offer.
 */
bool isUnsaved(const std::filesystem::path& copy, const std::string& scenePath);

/**
 * @brief Write what @p copy was made from.
 *
 * @param copy   The copy.
 * @param source What it was made from.
 */
void writeSource(const std::filesystem::path& copy, const Source& source);

/**
 * @brief Read what @p copy was made from.
 *
 * @param copy The copy.
 * @return What writeSource() wrote. Empty when that cannot be read.
 */
Source readSource(const std::filesystem::path& copy);

/**
 * @brief The project's files that are no longer what a copy was made from, so that a save after Recover writes over another's change.
 *
 * @param source From readSource().
 * @return Their paths from the project's root. A file that is gone is not one.
 */
std::vector<std::string> changedSince(const Source& source);

/**
 * @brief Find a scene of the open project that has a copy and whose file is gone.
 *
 * @param dir The folder of the copies.
 * @return The path of the missing file. None when there is no such scene.
 */
std::optional<std::string> sceneWithoutFile(const std::filesystem::path& dir);

/**
 * @brief Delete a copy with its terrains and materials, and its Source.
 *
 * @param copy The copy. Nothing happens when it is empty or not there.
 */
void discard(const std::filesystem::path& copy);

} // namespace SceneRecovery

} // namespace Vkm::Engine

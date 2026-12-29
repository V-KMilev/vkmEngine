#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "io/project/project.h"

namespace Vkm::Platform {
class FileLock;
}

namespace Vkm::Engine {

/**
 * @brief Copies of what is unsaved in a scene and in the project's settings, so that a crash does not lose it.
 *
 * A copy is deleted only when its changes were saved or the user gave them up.
 */
namespace SceneRecovery {

inline constexpr float INTERVAL = 60.0f;  ///< Between two copies while something is unsaved, in seconds.

/// What a copy was made from, and the project's settings with it, kept in a file beside it.
struct Source {
    std::string                     scene;         ///< The scene's file, as Roots::toProjectRelative() gives it.
    uint64_t                        fileHash = 0;  ///< Document::fileHash.
    std::map<std::string, uint64_t> assets;        ///< Resource::cooked of each asset that has a copy, by name.
    Project                         saved;         ///< ProjectView::saved.
    Project                         edited;        ///< FrameContext::project, with the unsaved edits.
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
 * @brief Claim a copy for as long as the answer lives, so that another editor does not take it for one that a crash left.
 *
 * @param copy The copy, which may not be there yet. Its folder must exist.
 * @return The claim. While another editor has the copy it is heldElsewhere(). It is not held either where the system cannot lock its file, which is logged.
 */
Platform::FileLock claim(const std::filesystem::path& copy);

/**
 * @brief The folder beside @p copy for the scene's unsaved terrains and materials (writeAssetCopies).
 *
 * @param copy The copy.
 * @return The folder. It may not exist.
 */
std::filesystem::path terrainsOf(const std::filesystem::path& copy);

/**
 * @brief Whether there is a copy that differs from the project's files, in the scene, in one of its assets or in the settings that were edited.
 *
 * @param copy      The copy.
 * @param scenePath The scene's file. Empty for one that was never saved.
 * @param project   What project.json holds.
 * @return True when there is a copy to offer.
 */
bool isUnsaved(const std::filesystem::path& copy, const std::string& scenePath, const Project& project);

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
 * @brief The scenes of the open project that have a copy.
 *
 * A scene that was never saved is not among them.
 *
 * @param dir The folder of the copies. One that does not exist holds none.
 * @return The path of each scene's file, which may be gone.
 */
std::set<std::string> scenesWithCopy(const std::filesystem::path& dir);

/**
 * @brief Delete a copy with its terrains and materials, its Source and the file of its claim.
 *
 * @param copy The copy, which nobody holds a claim on. Nothing happens when it is empty or not there.
 */
void discard(const std::filesystem::path& copy);

} // namespace SceneRecovery

} // namespace Vkm::Engine

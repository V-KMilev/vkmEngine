#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "mesh/lightmap_unwrap.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

class AssetFolder;

/**
 * @brief The only code that reads source art (docs/pipeline/inside.md, "The cook").
 *
 * A cook puts its rows in the folder's table and does not save it, because the table is written as a whole and many files are cooked in a row. Whoever cooks calls AssetFolder::saveChanges() after the last.
 */
namespace Cook {

/**
 * @brief Cook the asset @p name for the use @p use, unless its cooked file is up to date.
 *
 * A model file is always cooked as a whole. It can be called on any thread.
 *
 * @param folder The folder with the files. The new rows go into its table.
 * @param type   The kind of asset that @p name should be.
 * @param name   The asset's name.
 * @param use    How a texture is read. Other kinds ignore it.
 * @return Whether the row is up to date now, or is gone because the settings of the file list fewer levels than before. False when the files do not give such an asset, which is logged.
 */
bool cookAsset(AssetFolder& folder, AssetType type, const std::string& name, const TextureUse& use);

/**
 * @brief Cook everything in @p file that can be cooked without knowing its use: all parts of a model, a sound, a font, a `.material` or a `.terrain`.
 *
 * An image is refused, because its cook depends on its use.
 *
 * @param folder The folder with the file.
 * @param file   The path from the folder's root.
 * @return False when it could not be cooked, which is logged.
 */
bool cookFile(AssetFolder& folder, const std::string& file);

/**
 * @brief Cook a mesh of a model file with lightmap coordinates (LIGHTMAP_USE), and the levels that its settings make from it.
 *
 * A load takes them from then on (servingRow).
 *
 * It starts from the mesh as it is cooked without them, so the file is not parsed, and it can be cooked or loaded meanwhile. It can be called on any thread.
 *
 * @param folder   The folder with the file.
 * @param name     The full mesh, not a level of it.
 * @param progress As unwrapLightmap() calls it. The cook ends without it too, when a new export changed the mesh.
 * @return Whether the rows are up to date now. False when the cook was ended, when the mesh is not cooked yet, and, after logging why, when it cannot be unwrapped.
 */
bool cookUnwrapped(AssetFolder& folder, const std::string& name, const UnwrapProgress& progress);

/**
 * @brief The key (TableRow::cooked) that a sound, a font, a `.material` or a `.terrain` would be cooked with now.
 *
 * It reads the file at each call.
 *
 * @param folder The folder with the file.
 * @param file   The path from the folder's root.
 * @return The key. None for another kind of file, and when @p file cannot be read.
 */
std::optional<uint64_t> keyNow(AssetFolder& folder, const std::string& file);

/**
 * @brief Call cookFile() for every file in `assets/` of @p folder that it can cook and whose cooked files are out of date.
 *
 * It saves the table at the end. When all of them are cooked, the cooked files that no row names are deleted.
 *
 * @param folder The folder to cook. The rows go into its table.
 * @return Whether every file was cooked. False, without a message, when the process was asked to stop.
 */
bool cookFolder(AssetFolder& folder);

} // namespace Cook

} // namespace Vkm::Engine

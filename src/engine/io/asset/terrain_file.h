#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief The format of a .terrain file.
 *
 * It has the names of the layers' and the plants' assets where the terrain has handles, and the cook copies its body unchanged.
 */
namespace TerrainFile {

inline constexpr char MAGIC[4] = {'V', 'K', 'M', 'T'};  ///< The first bytes of the file. VERSION follows them.

inline constexpr uint32_t VERSION = 1;  ///< Of the body's layout. readBody() refuses any other.

/// The names in a body.
struct Names {
    std::array<std::string, MaterialAsset::MAX_LAYERS>            layers;
    std::vector<std::vector<std::pair<std::string, std::string>>> plants;  ///< For each foliage layer and each part of its plant: the mesh, then the material.
};

/**
 * @brief Make the body of a terrain, with names in place of handles.
 *
 * @param terrain   Where an asset was not found, the name that its reference keeps is written (AssetRef::missingName).
 * @param resources The graph that holds the assets. A hidden or unnamed one is written as no name, with a warning.
 * @return The bytes of the body.
 */
std::vector<uint8_t> encode(const TerrainAsset& terrain, const ResourceManager& resources);

/// What decode() gives.
struct Decoded {
    TerrainAsset terrain;  ///< Empty when the body was refused.
    Names        names;    ///< Of the assets for the terrain's handles.
    std::string  error;    ///< Why the body was refused, else empty.
};

/**
 * @brief Read a body.
 *
 * @param bytes As encode() wrote them.
 * @param size  The number of bytes.
 * @return The terrain with empty handles and their names, or only the error when the body is cut short, too long or outside the limits of a terrain.
 */
Decoded decode(const uint8_t* bytes, size_t size);

/**
 * @brief Set the references of a terrain to the assets of these names.
 *
 * Where the graph does not hold one, the reference keeps its name (AssetRef::missingName).
 *
 * @param terrain   As decode() returned it.
 * @param names     As decode() returned them.
 * @param resources The graph, with the materials and the meshes already loaded.
 */
void resolve(TerrainAsset& terrain, const Names& names, const ResourceManager& resources);

/**
 * @brief Write a .terrain file, as a whole or not at all.
 *
 * @param path      The file.
 * @param terrain   The terrain to write.
 * @param resources The graph that holds its assets.
 * @return False, after logging why, when it could not be written.
 */
bool write(const std::filesystem::path& path, const TerrainAsset& terrain, const ResourceManager& resources);

/// What readBody() gives.
struct Body {
    std::vector<uint8_t> bytes;  ///< Everything after the magic and the version.
    std::string          error;  ///< Why the file could not be read, else empty. It does not name the file.
};

/**
 * @brief Read the body of a .terrain file.
 *
 * @param path The file.
 * @return The body, or only the error when the file does not open, is not a terrain file, or has another version.
 */
Body readBody(const std::filesystem::path& path);

} // namespace TerrainFile

} // namespace Vkm::Engine

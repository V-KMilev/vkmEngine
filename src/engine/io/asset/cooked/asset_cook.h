#pragma once

#include <cstdint>
#include <filesystem>
#include <ios>
#include <string>
#include <vector>

#include "resource/asset_type.h"

namespace Vkm::Engine {

struct AnimationClipAsset;
struct AudioClipAsset;
struct FontAsset;
struct MaterialAsset;
struct MeshAsset;
struct SkeletonAsset;
struct TerrainAsset;
struct TextureAsset;

/**
 * @brief The binary format of cooked assets.
 *
 * A file holds the values in the byte order of the machine that wrote it, and a reader refuses the other order.
 */
namespace AssetCook {

constexpr uint16_t COOKER_VERSION = 35;  ///< Raise it when anything that the cooker writes changes: the layout of a kind, an importer's flag, the rule for mips or for welding. It is in every file's key and header, so a new version cooks everything again.

constexpr std::streamoff HEADER_BYTES = 4 + sizeof(uint32_t) + sizeof(uint16_t) * 2 + sizeof(uint64_t);  ///< The magic, the byte order marker, the kind, the version and the number of payload bytes. Written field by field, so without padding.

/**
 * @brief Write a cooked file, as a whole or not at all.
 *
 * Missing folders are created.
 *
 * @param path The file, named by its key.
 * @param mesh The asset to write. Each of the others takes one of its own kind.
 * @return False, after logging why, when the asset breaks the rules of its kind (findMeshFault and the like) or the file could not be written.
 */
[[nodiscard]] bool writeMesh         (const std::filesystem::path& path, const MeshAsset&          mesh);
[[nodiscard]] bool writeTexture      (const std::filesystem::path& path, const TextureAsset&       texture);
[[nodiscard]] bool writeSkeleton     (const std::filesystem::path& path, const SkeletonAsset&      skeleton);
[[nodiscard]] bool writeAnimationClip(const std::filesystem::path& path, const AnimationClipAsset& clip);
[[nodiscard]] bool writeAudioClip    (const std::filesystem::path& path, const AudioClipAsset&     audio);
[[nodiscard]] bool writeFont         (const std::filesystem::path& path, const FontAsset&          font);

/**
 * @brief Whether this build can read the cooked file at @p path.
 *
 * It checks the header and the size of the file, and logs nothing.
 *
 * @param type The kind of asset that the file should hold.
 * @param path The file, named by its key.
 * @return False when it is missing, is cut short, or has another kind or another cooker's version.
 */
[[nodiscard]] bool isCookedCurrent(AssetType type, const std::filesystem::path& path);

/**
 * @brief Read a cooked file.
 *
 * @param path The file.
 * @param out  Receives the asset. Unchanged when the read fails.
 * @return False, after logging why, when the header or the size is wrong, or the asset breaks the rules of its kind.
 */
[[nodiscard]] bool readMesh         (const std::filesystem::path& path, MeshAsset&          out);
[[nodiscard]] bool readTexture      (const std::filesystem::path& path, TextureAsset&       out);
[[nodiscard]] bool readSkeleton     (const std::filesystem::path& path, SkeletonAsset&      out);
[[nodiscard]] bool readAnimationClip(const std::filesystem::path& path, AnimationClipAsset& out);
[[nodiscard]] bool readAudioClip    (const std::filesystem::path& path, AudioClipAsset&     out);
[[nodiscard]] bool readFont         (const std::filesystem::path& path, FontAsset&          out);

/// readTexture() with no pixels read, for a host that shows none: @p out has its params alone.
[[nodiscard]] bool readTextureParams(const std::filesystem::path& path, TextureAsset& out);

/// readAudioClip() with no samples read, for a host that plays none: @p out has its length alone (Audio::Clip::makeUnheard).
[[nodiscard]] bool readAudioClipLength(const std::filesystem::path& path, AudioClipAsset& out);

/**
 * @brief Write and read the cooked file of a material.
 *
 * @param path     The file, named by its key. Written as a whole or not at all.
 * @param document The text of the document (io/asset/material_file.h).
 * @return False, after logging why, when the file could not be written or read.
 */
[[nodiscard]] bool writeMaterial(const std::filesystem::path& path, const std::string& document);
[[nodiscard]] bool readMaterial (const std::filesystem::path& path, std::string&       document);

/**
 * @brief Write and read the cooked file of a terrain.
 *
 * @param path The file, named by its key. Written as a whole or not at all.
 * @param body The body of the .terrain file (io/asset/terrain_file.h).
 * @return False, after logging why, when the file could not be written or read.
 */
[[nodiscard]] bool writeTerrain(const std::filesystem::path& path, const std::vector<uint8_t>& body);
[[nodiscard]] bool readTerrain (const std::filesystem::path& path, std::vector<uint8_t>&       body);

} // namespace AssetCook

} // namespace Vkm::Engine

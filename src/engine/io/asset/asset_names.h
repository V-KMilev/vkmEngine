#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "vkm_audio/decode.h"

#include "resource/asset_type.h"

namespace Vkm::Engine {

inline constexpr std::string_view                HDR_EXTENSION    = ".hdr";  ///< An image of light, such as a sky (Radiance RGBE).
inline constexpr std::array<std::string_view, 6> IMAGE_EXTENSIONS = {".jpg", ".jpeg", ".png", ".tga", ".bmp", HDR_EXTENSION};  ///< The lists are in lower case.
inline constexpr std::array<std::string_view, 4> MODEL_EXTENSIONS = {".gltf", ".glb", ".obj", ".fbx"};
inline constexpr std::array<std::string_view, 3> AUDIO_EXTENSIONS = Audio::DECODABLE_EXTENSIONS;
inline constexpr std::array<std::string_view, 2> FONT_EXTENSIONS  = {".ttf", ".otf"};
inline constexpr std::string_view                MATERIAL_EXTENSION = ".material";  ///< Made in the editor (io/asset/material_file.h).
inline constexpr std::string_view                TERRAIN_EXTENSION  = ".terrain";   ///< io/asset/terrain_file.h has the format.
inline constexpr std::string_view                IMPORT_EXTENSION   = ".import";    ///< The import settings of a file, where they are not the defaults. The whole name of the file comes before it: `rock.png.import`.

/// Return @p text with its ASCII letters in lower case.
std::string lowercase(std::string text);

/**
 * @brief The extension of @p path in lower case, as the lists above have it.
 *
 * @param path A file name or a path. The file need not exist.
 * @return With its dot, e.g. ".png". Empty when there is none.
 */
std::string lowercaseExtension(const std::filesystem::path& path);

/**
 * @brief The names of assets: the path of the file from the root of its folder and, when the file holds many assets, a ':' and the part, such as `assets/crate.glb:mesh0:lod1`.
 *
 * The parts of a model are `meshN`, `matN`, `skeleton`, `clipN` and `imgN`, numbered in the order of the file. A mesh part can be followed by `lodN` (level).
 */
namespace AssetName {

/// The file that @p name is in: everything before the first ':'.
std::string fileOf(const std::string& name);

/// Everything after the first ':', so empty for a whole file.
std::string partOf(const std::string& name);

/**
 * @brief The kind of an asset, from the extension of its file and from its part.
 *
 * @param name The name of an asset.
 * @return The kind. None for a whole model file, for an unknown extension or part, and for a name that is not UTF-8.
 */
std::optional<AssetType> kindOf(const std::string& name);

/**
 * @brief Whether @p file is a model file, judged by its extension.
 *
 * False when it is not UTF-8.
 */
bool isModel(const std::string& file);

/// `<file>:mesh<index>`.
std::string mesh(const std::string& file, int index);

/// `<full>:lod<number>`, for the coarser copy @p number of the mesh @p full, counted from 1.
std::string level(const std::string& full, uint32_t number);

/**
 * @brief The name of the full mesh that a name from level() was made of.
 *
 * @param name The name of any asset.
 * @return A view into @p name, empty when it names no level.
 */
std::string_view levelSource(std::string_view name);

/// `<file>:mat<index>`.
std::string material(const std::string& file, int index);

/**
 * @brief `<file>:skeleton`.
 *
 * A file has at most one.
 */
std::string skeleton(const std::string& file);

/// `<file>:clip<index>`.
std::string clip(const std::string& file, int index);

/**
 * @brief `<file>:img<index>`, for an image inside a model file.
 *
 * The file itself calls it `*<index>`.
 */
std::string image(const std::string& file, int index);

/// The path of a file's import settings: `<file>.import`.
std::string settingsOf(const std::string& file);

} // namespace AssetName

} // namespace Vkm::Engine

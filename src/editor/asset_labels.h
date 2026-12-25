#pragma once

#include <string>
#include <string_view>

#include "editor_icon.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct AudioClipAsset;

/**
 * @brief The stem of the file an asset's name refers to: "rocks" for "a/rocks.gltf:mesh0".
 *
 * @param name The asset's name.
 * @return A view into @p name, empty when it refers to no file, as "mesh:generator:cube".
 */
std::string_view assetFileStem(std::string_view name);

/**
 * @brief An asset's name as one word: "rocks" for "a/rocks.gltf:mesh0", "cube" for "mesh:generator:cube".
 *
 * @param name The asset's name.
 * @return The short name.
 */
std::string assetShortName(const std::string& name);

/**
 * @brief The name of an asset where there is little room: "ArmChair_1k:mat0" for "assets/models/ArmChair/ArmChair_1k.gltf:mat0".
 *
 * @param name The asset's whole name.
 * @return The caption. A name that refers to no file stays whole.
 */
std::string assetCaption(std::string_view name);

/**
 * @brief What a sound is: "0.14s; mono 44100 Hz; 0.1 MB".
 *
 * @param clip The sound.
 * @return Its length, its channels, its rate and its size in memory.
 */
std::string clipFacts(const AudioClipAsset& clip);

/**
 * @brief The glyph for an asset of @p type.
 *
 * @param type Any value, also one that is no asset type.
 * @return The glyph, or None for a value that is no asset type.
 */
EditorIcon assetIcon(AssetType type);

} // namespace Vkm::Engine

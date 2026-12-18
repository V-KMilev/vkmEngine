#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

class ResourceManager;

inline constexpr const char* MATERIAL_MAPS_KEY = "textures";  ///< Holds a document's maps, each under the key of its TexField.

/// One texture field of MaterialAsset, with its key in JSON, which never changes, and how its image is read.
struct TexField {
    const char*                    key;
    TextureHandle MaterialAsset::* member;
    TextureUsage                   usage;
};
// Sized by the macro, so that no row is left empty when a map is removed.
#define VKM_MATERIAL_MAP_FIELD(key, member, slot, usage, doc) {#key, &MaterialAsset::member, TextureUsage::usage},
inline constexpr std::array<TexField, MATERIAL_MAP_COUNT> MATERIAL_TEXTURE_FIELDS = {{
    VKM_MATERIAL_MAPS(VKM_MATERIAL_MAP_FIELD)
}};
#undef VKM_MATERIAL_MAP_FIELD

/**
 * @brief How a material reads one of its maps. The metallic-roughness map is read together with the normal map, and the albedo of an alpha-masked material as a cut-out (TextureAlpha).
 *
 * @param field    A row of MATERIAL_TEXTURE_FIELDS.
 * @param document As materialToJson() writes it.
 * @return The use that the texture is loaded under.
 */
TextureUse materialMapUse(const TexField& field, const nlohmann::json& document);

/**
 * @brief The same for a material that is loaded.
 *
 * @param member    One of the maps of the material.
 * @param material  Its type and its normal map decide the use.
 * @param resources The graph that holds the normal map.
 * @return The use that the texture is loaded under.
 */
TextureUse materialMapUse(
    TextureHandle MaterialAsset::* member,
    const MaterialAsset& material,
    const ResourceManager& resources
);

/**
 * @brief The textures of a material, each with the use it is read under, in the order of MATERIAL_TEXTURE_FIELDS.
 *
 * @param document A material's document. A map name that is not a string throws.
 * @return The name and the use of each map. The name is empty where the document has none.
 */
std::array<std::pair<std::string, TextureUse>, MATERIAL_MAP_COUNT> materialMaps(
    const nlohmann::json& document
);

/**
 * @brief Make a material from its document. A missing key gives the default, and an unknown one is dropped with a warning.
 *
 * @param document  As materialToJson() writes it. A value of the wrong type throws.
 * @param name      The name of the material, for the log.
 * @param maps      The loaded textures, in the order of materialMaps(). Where one did not load, its name is kept (MaterialAsset::unresolvedMaps).
 * @param resources The graph that holds @p maps. A handle that it does not hold counts as empty.
 * @return The material, without a name.
 */
MaterialAsset materialFromJson(
    const nlohmann::json& document,
    const std::string& name,
    const std::array<TextureHandle, MATERIAL_MAP_COUNT>& maps,
    const ResourceManager& resources
);

/**
 * @brief Make the document of a material: its PBR values, and its maps by name.
 *
 * @param material  The material to write. Where a map was never found, the name that was kept is written.
 * @param resources The graph that holds its textures.
 * @return The document, as in a `.material` file and in a cooked material.
 */
nlohmann::json materialToJson(const MaterialAsset& material, const ResourceManager& resources);

/**
 * @brief Read a `.material` file.
 *
 * @param path     The file.
 * @param document Receives the document. Unchanged when the read fails.
 * @return False, after logging why, when the file is missing or is not a JSON object.
 */
bool readMaterialFile(const std::filesystem::path& path, nlohmann::json& document);

/**
 * @brief Write a `.material` file, as a whole or not at all.
 *
 * @param path     Missing folders are created.
 * @param document As materialToJson() writes it.
 * @return False, after logging why, when it could not be written.
 */
bool writeMaterialFile(const std::filesystem::path& path, nlohmann::json document);

} // namespace Vkm::Engine

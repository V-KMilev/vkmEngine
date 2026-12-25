#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

#include "resource/asset/material_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief What a decal lands on, told apart by motion: a surface that moves through a decal's box would carry its paint along.
 */
enum class LandsOn : uint8_t {
    Scenery = 0,  ///< What never moves: meshes with Mesh::movable off, the terrain and its plants.
    Movable = 1,  ///< What moves, posed or not: paint a moving thing wears.
    All     = 2,  ///< Both.
    Count
};

/**
 * @brief A material laid onto the surfaces inside the unit cube of its Transform, such as a splat, a scorch mark or a dent.
 *
 * It projects along the entity's forward direction and is lit with the surface it lies on.
 */
struct Decal {
    AssetRef<MaterialAsset> material;
    glm::vec3               color     = glm::vec3(1.0f);
    float                   angleFade = 0.5f;
    float                   strength  = 1.0f;
    LandsOn                 landsOn   = LandsOn::Scenery;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::LandsOn, "Scenery", "Movable", "All")

VKM_REFLECT_BEGIN(::Vkm::Engine::Decal)
    VKM_F(material, "What it lays: its color, roughness, metal and occlusion, and its normal map; its albedo map's alpha is the shape")
    VKM_F(color, "Multiplies the material's albedo, so one material serves every color")
    VKM_F(angleFade, 0.0f, 1.0f, "How wide the fade is as the surface turns away from the projector; 0 is a hard cut")
    VKM_F(strength, 0.0f, 1.0f, "Fades the whole decal, color and surface alike; the material's opacity is the share of its color that covers")
    VKM_F(landsOn, "Scenery for what never moves, Movable for paint a moving thing wears, All for both")
VKM_REFLECT_END()

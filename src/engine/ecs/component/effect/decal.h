#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

#include "resource/asset/material_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief A picture projected onto the surfaces around it, such as a bullet hole or a scorch mark. It goes along the entity's forward direction, inside the unit cube of its Transform.
 */
struct Decal {
    AssetRef<MaterialAsset> material;
    glm::vec3               color     = glm::vec3(1.0f);
    float                   angleFade = 0.5f;
    float                   opacity   = 1.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Decal)
    VKM_F(material, "Its albedo, with alpha, is what lands on the surface")
    VKM_F(color, "Multiplies the material's albedo, so one material serves every color")
    VKM_F(angleFade, 0.0f, 1.0f, "How wide the fade is as the surface turns away from the projector; 0 is a hard cut")
    VKM_F(opacity, 0.0f, 1.0f, "How much of the material lands")
VKM_REFLECT_END()

#pragma once

#include <glm/glm.hpp>

#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

/// Flattened projected decal for the frame: the material lands on surfaces inside the box.
struct DecalData {
    glm::mat4      model{1.0f};       ///< World transform of a unit cube centered on the entity.
    glm::mat4      invModel{1.0f};    ///< World -> decal local, for the box test + UVs.
    MaterialHandle material;
    glm::vec4      tint{1.0f};        ///< The decal's color and opacity, multiplying the material's albedo.
    float          angleFade = 0.0f;  ///< Fade width as the surface turns away from the projector.
};

} // namespace Vkm::Engine

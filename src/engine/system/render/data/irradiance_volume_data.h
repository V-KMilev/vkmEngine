#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// Flattened irradiance volume for the frame, as the renderer uploads it.
struct IrradianceVolumeData {
    glm::vec3 center{0.0f};       ///< World space.
    glm::vec3 halfExtents{0.0f};

    glm::uvec3 resolution{0};  ///< Probe counts per axis.

    float blendDistance = 0.0f;  ///< Fade-in depth inside the box, meters.
};

} // namespace Vkm::Engine

#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// Flattened irradiance volume for the frame, as the renderer uploads it.
struct IrradianceVolumeData {
    glm::vec3 center{0.0f};       ///< World space.
    glm::vec3 halfExtents{0.0f};

    uint32_t resolutionX = 0;  ///< Probe counts per axis.
    uint32_t resolutionY = 0;
    uint32_t resolutionZ = 0;

    float intensity     = 1.0f;  ///< Linear-HDR multiplier.
    float blendDistance = 0.0f;  ///< Fade-in depth inside the box, meters.
};

} // namespace Vkm::Engine

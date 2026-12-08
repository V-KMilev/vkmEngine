#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Indirect light for the inside of a box, from a grid of probes.
 *
 * The box is centered on the Transform. A scene uses one volume, which findIrradianceVolume() picks.
 */
struct IrradianceVolume {
    static constexpr uint32_t MAX_RESOLUTION = 64;  ///< The most probes along one axis.

    static constexpr uint32_t MAX_PROBES = 4096;  ///< The most probes in the whole grid.

    glm::vec3 halfExtents = glm::vec3(10.0f, 5.0f, 10.0f);

    uint32_t resolutionX = 8;
    uint32_t resolutionY = 4;
    uint32_t resolutionZ = 8;

    float intensity = 1.0f;

    float blendDistance = 1.0f;

    /**
     * @brief The size of the probe grid as it is used.
     *
     * A scene file may ask for more.
     *
     * @param volume The volume.
     * @return The probes along each axis, within MAX_RESOLUTION and MAX_PROBES.
     */
    static glm::uvec3 clampedResolution(const IrradianceVolume& volume);
};

/**
 * @brief The irradiance volume that the scene uses.
 *
 * @param scene The scene to search.
 * @return The one with a Transform and the lowest slot, or null.
 */
EntityId findIrradianceVolume(const Scene& scene);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::IrradianceVolume)
    VKM_F(halfExtents, 0.1f, 1000.0f, "Half its box, in meters")
    VKM_F(resolutionX, 1.0f, IrradianceVolume::MAX_RESOLUTION, "Probes along X")
    VKM_F(resolutionY, 1.0f, IrradianceVolume::MAX_RESOLUTION, "Probes along Y")
    VKM_F(resolutionZ, 1.0f, IrradianceVolume::MAX_RESOLUTION, "Probes along Z")
    VKM_F(intensity, 0.0f, 8.0f, "Scales its baked light")
    VKM_F(blendDistance, 0.0f, 50.0f, "How far inside the box its light fades in; 0 is a hard edge")
VKM_REFLECT_END()

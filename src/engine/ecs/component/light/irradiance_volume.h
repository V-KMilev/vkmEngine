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

    float spacing = 2.5f;

    float blendDistance = 1.0f;

    /**
     * @brief The fewest probes along each axis that stand no farther apart than its spacing.
     *
     * @param volume The volume.
     * @return Whole numbers from 1 up, in floats, as a small spacing in a large box asks for more than an integer holds.
     */
    static glm::vec3 unclampedResolution(const IrradianceVolume& volume);

    /**
     * @brief The size of the probe grid as it is used.
     *
     * @param volume The volume.
     * @return unclampedResolution(), or fewer where that is past MAX_RESOLUTION or MAX_PROBES.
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
    VKM_F(spacing, 0.1f, 100.0f, "How far apart its probes stand at most, in meters; less is finer light and a longer bake")
    VKM_F(blendDistance, 0.0f, 50.0f, "How far inside the box its light fades in; 0 is a hard edge")
VKM_REFLECT_END()

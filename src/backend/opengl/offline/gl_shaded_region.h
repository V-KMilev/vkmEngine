#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/math/aabb.h"

namespace Vkm::Engine {

/**
 * @brief What a capture reads of the world: more than its box, as what stands just outside shows in it and lights it.
 *
 * @param box World box the capture describes.
 * @return The box grown by its largest half-extent on every side.
 */
Math::AABB captureRegion(const Math::AABB& box);

/**
 * @brief A capture's box as the sun sees it, and the one rule for what shades it.
 *
 * The light's space looks down -z: what lies nearer the sun has the greater z.
 */
struct ShadedRegion {
    static constexpr uint32_t MAP_SIDE = 2048;  ///< Texels a side of the map drawn over the footprint, whatever the box's size, as a capture's own faces are.

    glm::mat4  toLight = glm::mat4(1.0f);  ///< From the world to the light's space.
    Math::AABB receivers;                  ///< In the light's space: the box's footprint across, and along the sun all its capture reads (captureRegion), grown by margin.
    float      margin  = 0.0f;             ///< In meters: the SHADOW_RIM texels of the map that a filter reads past the footprint.

    /**
     * @brief Sees a box from the sun.
     *
     * @param box World box a capture describes.
     * @param sun The direction it shines along, of any length but zero.
     * @return Its receivers, and the way into the light's space.
     */
    static ShadedRegion of(const Math::AABB& box, const glm::vec3& sun);

    /**
     * @brief A box as the sun sees it.
     *
     * @param world World box.
     * @return Around it in the light's space.
     */
    Math::AABB seen(const Math::AABB& world) const { return Math::transform(toLight, world); }

    /**
     * @brief Whether a caster shades the box, from however far toward the sun.
     *
     * @param caster Its box as the sun sees it (seen()).
     * @return False where it lies beside the footprint, or wholly behind what the capture reads.
     */
    bool isShadedBy(const Math::AABB& caster) const {
        return caster.max.x >= receivers.min.x && caster.min.x <= receivers.max.x
            && caster.max.y >= receivers.min.y && caster.min.y <= receivers.max.y
            && caster.max.z >= receivers.min.z;
    }
};

} // namespace Vkm::Engine

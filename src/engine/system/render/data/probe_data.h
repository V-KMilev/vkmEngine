#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief Flattened reflection probe for the frame, blended over the global IBL in its box.
 */
struct ProbeData {
    glm::vec3 position{0.0f};     ///< World space.
    glm::vec3 halfExtents{0.0f};  ///< Influence box, for parallax correction + falloff.
    float     falloff    = 0.0f;  ///< Fraction of the half-extent fading to the global IBL.
    uint32_t  entitySlot = 0;     ///< The entity slot it was gathered from, which keys its baked capture, as list order moves when a probe is destroyed.
};

} // namespace Vkm::Engine

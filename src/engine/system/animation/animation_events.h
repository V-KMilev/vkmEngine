#pragma once

#include <string>

#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Sent when a rig's playback passes one of its clip's markers.
 */
struct AnimationEvent {
    EntityId    entity;  ///< Has the Animator.
    std::string marker;  ///< The ClipMarker's name.
};

} // namespace Vkm::Engine

#pragma once

#include <string_view>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Makes a character's steps and landings heard, on the entity of its CharacterController: FootstepSystem plays the GroundSound underfoot at each footstep marker of the clip its rig plays, and as it lands out of the air.
 *
 * A clip without markers makes no steps. In snow, a step sounds of snow and not of the ground.
 */
struct Footsteps {
    static constexpr std::string_view MARKER = "footstep";  ///< The name of the clips' markers.

    float volume         = 1.0f;
    float crouchedVolume = 0.5f;
    float spread         = 0.15f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Footsteps)
    VKM_F(volume, 0.0f, 2.0f, "How loud its steps and landings are")
    VKM_F(crouchedVolume, 0.0f, 2.0f, "How loud its steps are crouched or prone")
    VKM_F(spread, 0.0f, 1.0f, "How much each step's pitch and loudness change at random, as a share, so that a stride does not repeat")
VKM_REFLECT_END()

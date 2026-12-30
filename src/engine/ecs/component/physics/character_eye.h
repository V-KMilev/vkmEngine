#pragma once

#include <optional>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief The eye of a first-person character, on a child of its CharacterController: it has the same share of the capsule's height in every stance, and moves there smoothly as the stance changes.
 *
 * Place the child where the eye of the standing character is. Every tick writes how high the eye is into its Transform, so a shot leaves from where the child is in the tick. A frame between two ticks draws it in between (docs/physics/using.md, "The character controller").
 */
struct CharacterEye {
    float easeTime = 0.12f;
    float drop     = 0.0f;  ///< How far below the height of its stance the game wants it, in m, such as in a slide. Kept until the game changes it.

    std::optional<float> standing;      ///< Read-only. How high it is in its parent while the character stands: where the first tick found it.
    float                speed = 0.0f;  ///< Read-only. How fast it rises, in m/s.
};

} // namespace Vkm::Engine

// Only the setting is saved. The other fields change in play.
VKM_REFLECT_BEGIN(::Vkm::Engine::CharacterEye)
    VKM_F(easeTime, 0.0f, 10.0f, "Seconds until a change of stance has a tenth of its way left; 0 moves it at once")
VKM_REFLECT_END()

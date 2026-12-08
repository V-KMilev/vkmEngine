#pragma once

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief The ear of the scene: spatial sounds are heard from where its entity is and how it is turned.
 *
 * Without an active one, the active camera is the ear.
 */
struct AudioListener {
    bool active = true;

    float volume = 1.0f;
};

/**
 * @brief The listener that the scene is heard from.
 *
 * @param scene The scene to search.
 * @return The active one with a Transform and the lowest slot, or null.
 */
EntityId findActiveListener(const Scene& scene);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::AudioListener)
    VKM_F(active, "One listener is heard: of several, the lowest-numbered entity")
    VKM_F(volume, 0.0f, 1.0f, "Gain for everything it hears, under the player's volume")
VKM_REFLECT_END()

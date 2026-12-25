#pragma once

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Hides an entity and everything below it: nothing there is drawn, gives light, makes a sound or takes the pointer.
 *
 * Bodies still collide and behaviors still run.
 */
struct Hidden {};

/**
 * @brief Hide an entity and everything below it, or show it again.
 *
 * @param scene  The world @p entity is in.
 * @param entity A null or dead one changes nothing. A Hidden above it still hides it.
 * @param hidden False shows it.
 */
void setHidden(Scene& scene, EntityId entity, bool hidden);

/**
 * @brief Whether an entity has a Hidden at or above it.
 *
 * During a frame, HiddenSet answers the same without the walk.
 *
 * @param scene  The world @p entity is in.
 * @param entity A null or dead one is not hidden.
 * @return True when it or an entity above it has a Hidden.
 */
bool isHidden(const Scene& scene, EntityId entity);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Hidden)
VKM_REFLECT_END()

#pragma once

#include "ecs/entity.h"
#include "ecs/scene.h"
#include "ecs/prefab_instances.h"

namespace Vkm::Engine {

/**
 * @brief Whether @p parent is in a prefab instance.
 *
 * The scene would not save a new child of it.
 *
 * @param scene  Holds @p parent.
 * @param parent The wanted parent. Null or a dead entity refuses nothing.
 * @return True when no entity may be put under @p parent.
 */
inline bool refusesNewChild(const Scene& scene, EntityId parent) {
    return parent && scene.isAlive(parent) && Prefab::instanceRootOf(scene, parent);
}

/**
 * @brief The parent that a copy gets when it asks for @p wanted.
 *
 * @param scene  Holds @p wanted.
 * @param wanted The wanted parent, or null.
 * @return @p wanted, or null when it is dead or refuses a new child.
 */
inline EntityId copyParent(const Scene& scene, EntityId wanted) {
    if (!wanted || !scene.isAlive(wanted) || refusesNewChild(scene, wanted)) return {};
    return wanted;
}

} // namespace Vkm::Engine

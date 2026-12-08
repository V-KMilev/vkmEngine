#pragma once

#include <algorithm>
#include <vector>

#include "ecs/entity.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/prefab_instances.h"

namespace Vkm::Engine {

/**
 * @brief What a click in the viewport on @p hit selects.
 *
 * The first click on a part of a prefab instance selects the whole instance. When the instance or a part of it is active already, the click selects the part.
 *
 * @param scene  Holds the entities.
 * @param hit    What the click landed on.
 * @param active The active entity before the click, or null.
 * @return @p hit, or the root of the prefab instance it is part of.
 */
inline EntityId clickTarget(const Scene& scene, EntityId hit, EntityId active) {
    const EntityId root = Prefab::instanceRootOf(scene, hit);
    if (!root) return hit;
    const bool inside = active == root || HierarchyOperations::isAncestorOf(scene, root, active);
    return active && inside ? hit : root;
}

/**
 * @brief Whether a click in the viewport may land on @p entity.
 *
 * @param scene  Holds the entities.
 * @param entity The entity that a click would land on.
 * @param held   The entities that the Hierarchy hides or locks, each with its whole subtree.
 * @return False when the entity is one of @p held or below one.
 */
inline bool pickable(const Scene& scene, EntityId entity, const std::vector<EntityId>& held) {
    if (held.empty()) return true;
    bool free = true;
    HierarchyOperations::forSelfAndAncestors(scene, entity, [&](EntityId at) {
        free = std::find(held.begin(), held.end(), at) == held.end();
        return free;
    });
    return free;
}

} // namespace Vkm::Engine

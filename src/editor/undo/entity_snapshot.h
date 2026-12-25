#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "ecs/entity.h"
#include "ecs/entity_copy.h"

namespace Vkm::Engine {

class Scene;
struct ScriptComponent;

/**
 * @brief A copy of an entity with everything under it, for an undo step or a duplicate.
 */
struct SubtreeSnapshot {
    std::vector<EntityId> entities;    ///< The top one first, and each parent before its children.
    std::vector<EntityId> parents;     ///< The parent of each entity, in the same order. Null for the top one, whose parent is rootParent.
    EntityCopy            values;      ///< Their components, in the same order.
    EntityId              rootParent;  ///< Null when the top entity was at the top of the scene.
    EntityId              rootNext;    ///< The sibling after the top entity, or null when it was the last.
    std::string           prefab;      ///< The prefab that the top entity was a part of. Its PrefabEntity::uid counts in this one alone. Empty outside an instance.

    /**
     * @brief Copy @p root and everything under it.
     *
     * @param scene The open world.
     * @param root  The top entity.
     * @return The copy, empty when @p root is not alive.
     */
    static SubtreeSnapshot capture(const Scene& scene, EntityId root);

    /**
     * @brief Take @p root and everything under it out of the scene.
     *
     * No entity made since gets one of their slots, so apply() can bring them back.
     *
     * @param scene The open world.
     * @param root  The top entity, which must be alive.
     * @return The copy.
     */
    static SubtreeSnapshot extract(Scene& scene, EntityId root);

    /**
     * @brief Bring the entities back with the ids they had, at the same place in the hierarchy.
     *
     * Nothing comes back when another entity has one of their slots.
     *
     * @param scene The scene they were copied from.
     * @return The top entity, or null when nothing was brought back.
     */
    EntityId apply(Scene& scene) const;

    /**
     * @brief Make a copy of the entities in new slots, under the same parent.
     *
     * References among them name the copies.
     *
     * @param scene The scene they were copied from.
     * @return The copy's top entity, or null for an empty snapshot.
     */
    EntityId applyCopy(Scene& scene) const;

    /**
     * @brief Whether the snapshot holds @p entity.
     *
     * @param entity The entity.
     * @return True when it does.
     */
    bool contains(EntityId entity) const;

    /// The bytes that the snapshot holds outside its own object.
    size_t heapBytes() const;

    /// Call @p fn on each ScriptComponent in the snapshot.
    void forEachScript(const std::function<void(ScriptComponent&)>& fn);

    /// The top entity, or null for an empty snapshot.
    EntityId root() const { return entities.empty() ? EntityId{} : entities.front(); }
};

/**
 * @brief The sibling to insert before: @p next, when it is alive and a child of @p parent.
 *
 * @param scene  The scene.
 * @param parent The parent it must have.
 * @param next   The sibling, or null.
 * @return @p next, or null, which means at the end.
 */
EntityId siblingUnder(const Scene& scene, EntityId parent, EntityId next);

} // namespace Vkm::Engine

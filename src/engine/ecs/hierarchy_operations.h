#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"

namespace Vkm::Engine {
struct Transform;
}

namespace Vkm::Engine::HierarchyOperations {

/**
 * @brief Put an entity below a parent.
 *
 * Its Transform stays as it is.
 *
 * A cycle logs a warning and changes nothing.
 *
 * @param scene  The scene that holds both entities.
 * @param child  The entity to move.
 * @param parent The new parent.
 * @param before The child of @p parent to go in front of. Null, or no child of it, puts @p child last.
 */
void setParent(Scene& scene, EntityId child, EntityId parent, EntityId before = {});

/**
 * @brief Take an entity away from its parent.
 *
 * Either of the two that then has no parent and no children loses its Hierarchy and its WorldTransform.
 *
 * @param scene  The scene that holds the entity.
 * @param entity Nothing happens when it has no parent.
 */
void removeFromParent(Scene& scene, EntityId entity);

/**
 * @brief Work out the world matrix of an entity from the Transforms as they are now.
 *
 * It may have no inverse, so to bring something into the entity's space use spaceOf().
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity. A parent without a Transform ends the chain.
 * @return The world matrix.
 */
glm::mat4 computeWorldMatrix(const Scene& scene, EntityId entity);

/**
 * @brief Whether an entity has an axis scaled to zero or nearly so, by its own scale and those above it, so that a body below it waits.
 *
 * That is when the thinnest axis of each, multiplied together, is under the square root of a float's epsilon, about 1 to 2,900. A body's place is kept in the world, which rounds it, and that rounding grows as the scale shrinks: below this a place read back under the entity has lost more of its digits than it kept. A thing that shrinks by a share of its size each frame gets there.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity.
 * @return False for null too.
 */
bool isFlattened(const Scene& scene, EntityId entity);

/**
 * @brief The ways between the world and an entity's own space, each the inverse of the other.
 */
struct Space {
    glm::mat4 toWorld   = glm::mat4(1.0f);
    glm::mat4 fromWorld = glm::mat4(1.0f);
};

/**
 * @brief The space of an entity, to bring a point, a direction or a pose into it or out of it.
 *
 * An axis scaled to zero, or so near it that there is no finite inverse, counts as scaled by 1: what is brought in stands right when that axis is at 1 again. For an entity that is not isFlattened(), Space::toWorld is computeWorldMatrix(), to the bit.
 *
 * @param scene  The scene that holds the entity.
 * @param entity Null stands for the world itself.
 * @return Both ways.
 */
Space spaceOf(const Scene& scene, EntityId entity);

/**
 * @brief The space of an entity as bodies are placed in it: an axis counts as scaled by 1 as soon as bodies wait for it (isFlattened).
 *
 * @param scene  The scene that holds the entity.
 * @param entity Null stands for the world itself.
 * @return Both ways.
 */
Space bodySpaceOf(const Scene& scene, EntityId entity);

/**
 * @brief The Transform with which an entity below @p parent stands where @p pose puts it below @p from.
 *
 * For an entity that goes to another parent, give its own Transform and the parent that it leaves. It keeps its turn, even when it is scaled to zero. An axis scaled to zero in either parent counts as scaled by 1, as in spaceOf().
 *
 * @param scene  The scene that holds the parents.
 * @param parent Null stands for the world itself.
 * @param pose   The pose wanted, relative to @p from.
 * @param from   Null stands for the world itself. The same as @p parent gives @p pose back, to the bit.
 * @return The Transform, relative to @p parent.
 */
Transform localTransformUnder(const Scene& scene, EntityId parent, const Transform& pose, EntityId from = {});

/**
 * @brief The parent of an entity.
 *
 * @param scene  Scene holding the links.
 * @param entity Any value.
 * @return The parent, or null when it has none.
 */
inline EntityId parentOf(const Scene& scene, EntityId entity) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(entity);
    return node ? node->parent() : EntityId{};
}

namespace Detail {

/**
 * @brief The queue of a breadth-first search, which reuses the thread's memory.
 *
 * The thread_local is in vkm_core: in this header every gameplay module would register its destructor, and glibc would not unload the module.
 */
class SearchQueue {
    public:
        SearchQueue();
        ~SearchQueue();

        SearchQueue(const SearchQueue& other) = delete;
        SearchQueue& operator=(const SearchQueue& other) = delete;

        SearchQueue(SearchQueue && other) = delete;
        SearchQueue& operator=(SearchQueue && other) = delete;

    public:
        std::vector<EntityId>& entries() { return m_queue; }

    private:
        std::vector<EntityId> m_queue;
};

} // namespace Detail

/**
 * @brief Call @p fn with each direct child, in their order.
 *
 * @tparam Fn Takes an EntityId.
 * @param scene  Scene holding the links.
 * @param parent The parent.
 * @param fn     Callable as void(EntityId). It may detach or destroy that child.
 */
template<typename Fn>
void forEachChild(const Scene& scene, EntityId parent, Fn&& fn) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(parent);
    if (!node) return;

    for (EntityId child = node->firstChild(); child;) {
        const EntityId next = scene.get<Hierarchy>(child).nextSibling();
        fn(child);
        child = next;
    }
}

/**
 * @brief Call @p fn with an entity, its parent and so on up to the root.
 *
 * @tparam Fn Takes an EntityId, returns bool.
 * @param scene  Scene holding the links.
 * @param entity The first one visited.
 * @param fn     Callable as bool(EntityId). False stops the walk.
 */
template<typename Fn>
void forSelfAndAncestors(const Scene& scene, EntityId entity, Fn&& fn) {
    for (EntityId at = entity; at; at = parentOf(scene, at)) {
        if (!fn(at)) return;
    }
}

/**
 * @brief The entity nearest to @p root that @p match accepts, at or below it.
 *
 * @tparam Match Takes an EntityId, returns bool.
 * @param scene Scene holding the links.
 * @param root  The first one asked.
 * @param match Callable as bool(EntityId).
 * @return The entity, or null when none matches.
 */
template<typename Match>
EntityId findInSelfOrDescendantsIf(const Scene& scene, EntityId root, Match match) {
    if (!root) return {};
    if (match(root)) return root;

    Detail::SearchQueue queue;
    std::vector<EntityId>& pending = queue.entries();
    pending.push_back(root);
    for (size_t i = 0; i < pending.size(); ++i) {
        EntityId found{};
        forEachChild(scene, pending[i], [&](EntityId child) {
            if (!found && match(child)) found = child;
            pending.push_back(child);
        });
        if (found) return found;
    }
    return {};
}

/**
 * @brief The entity nearest to @p root that has a T, at or below it.
 *
 * @tparam T The component to look for.
 * @param scene The scene to search.
 * @param root  The first one asked.
 * @return The entity, or null when none has.
 */
template<typename T>
EntityId findInSelfOrDescendants(const Scene& scene, EntityId root) {
    return findInSelfOrDescendantsIf(scene, root, [&](EntityId id) { return scene.has<T>(id); });
}

/**
 * @brief The entity nearest to @p root with a given Name, at or below it.
 *
 * @param scene The scene to search.
 * @param root  The first one asked.
 * @param name  The whole name.
 * @return The entity, or null when none has it.
 */
inline EntityId findNamed(const Scene& scene, EntityId root, std::string_view name) {
    return findInSelfOrDescendantsIf(scene, root, [&](EntityId id) {
        const Name* named = scene.tryGet<Name>(id);
        return named && name == named->value;
    });
}

/**
 * @brief The entity nearest to @p leaf that has a T, at or above it.
 *
 * @tparam T The component to look for.
 * @param scene The scene to search.
 * @param leaf  The first one asked.
 * @return The entity, or null when none has.
 */
template<typename T>
EntityId findInSelfOrAncestors(const Scene& scene, EntityId leaf) {
    EntityId found{};
    forSelfAndAncestors(scene, leaf, [&](EntityId at) {
        if (scene.has<T>(at)) found = at;
        return !found;
    });
    return found;
}

/**
 * @brief Whether @p ancestor is above @p node.
 *
 * @param scene    Scene holding the links.
 * @param ancestor The entity to look for.
 * @param node     The entity to start above.
 * @return False too when both are the same entity.
 */
inline bool isAncestorOf(const Scene& scene, EntityId ancestor, EntityId node) {
    if (!ancestor || ancestor == node) return false;

    bool found = false;
    forSelfAndAncestors(scene, parentOf(scene, node), [&](EntityId at) {
        found = at == ancestor;
        return !found;
    });
    return found;
}

/**
 * @brief List an entity and everything below it, each parent before its children.
 *
 * @param scene Scene holding the links.
 * @param root  The first in the result.
 * @return The entities. Empty when @p root is dead.
 */
std::vector<EntityId> collectSubtree(const Scene& scene, EntityId root);

} // namespace Vkm::Engine::HierarchyOperations

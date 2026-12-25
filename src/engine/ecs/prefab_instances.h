#pragma once

#include <cstdint>
#include <map>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

} // namespace Vkm::Engine

namespace Vkm::Engine::Prefab {

/**
 * @brief The root of the prefab instance that an entity is part of.
 *
 * @param scene The scene that holds the entity.
 * @param id    The first one asked, then its parents.
 * @return The nearest entity with a PrefabInstance, or null.
 */
EntityId instanceRootOf(const Scene& scene, EntityId id);

/**
 * @brief Whether an entity is inside a prefab instance.
 *
 * @param scene The scene that holds the entity.
 * @param id    The entity.
 * @return True when an entity above @p id has a PrefabInstance.
 */
bool isInsideInstance(const Scene& scene, EntityId id);

/**
 * @brief Whether an instance's prefab could not be built, so that the scene holds only its reference.
 *
 * @param scene The scene that holds the entity.
 * @param id    The entity.
 * @return True when @p id has a PrefabInstance but not the PrefabEntity that a build gives its root.
 */
bool isUnbuiltInstance(const Scene& scene, EntityId id);

/**
 * @brief The slots of an instance's entities, by their uid in the prefab.
 *
 * A scene file keeps them (`"slots"`), so a reference by slot still holds after a load.
 */
using BuiltSlots = std::map<uint32_t, uint32_t>;

/**
 * @brief The slots of the entities of an instance.
 *
 * @param scene The scene that holds the instance.
 * @param root  The instance's root, which is not in the result.
 * @return The slot of each PrefabEntity below the root.
 */
BuiltSlots builtSlotsOf(const Scene& scene, EntityId root);

} // namespace Vkm::Engine::Prefab

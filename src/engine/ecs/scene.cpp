#include "ecs/scene.h"

#include <vector>

#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/entity_copy.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

void Scene::destroyEntity(EntityId id) {
    VKM_ASSERT(isAlive(id), "Scene::destroyEntity called with dead/stale entity");
    if (!isAlive(id)) return;

    const Hierarchy* node = tryGet<Hierarchy>(id);
    if (!node || !node->firstChild()) {
        destroyLeaf(id);
        return;
    }
    // Children before parents. An observer may have destroyed others of the list, as a ragdoll does with its bones.
    const std::vector<EntityId> subtree = HierarchyOperations::collectSubtree(*this, id);
    for (auto it = subtree.rbegin(); it != subtree.rend(); ++it) {
        if (isAlive(*it)) destroyLeaf(*it);
    }
}

void Scene::destroyLeaf(EntityId id) {
    for (ISceneObserver* observer : m_observers) {
        observer->onEntityDestroyed(id);
    }
    HierarchyOperations::removeFromParent(*this, id);

    m_components.forEach([&](ISparseSet& set) { set.removeIfPresent(id.slot()); });
    m_entityAllocator.free(id.key);
}

EntityCopy Scene::copyEntities(const std::vector<EntityId>& entities) const {
    EntityCopy copy;
    copy.m_count = entities.size();
    std::vector<uint32_t> slots;
    std::vector<uint32_t> places;
    slots.reserve(entities.size());
    places.reserve(entities.size());
    for (size_t place = 0; place < entities.size(); ++place) {
        VKM_ASSERT(isAlive(entities[place]), "Scene::copyEntities called with a dead/stale entity");
        slots.push_back(entities[place].slot());
        places.push_back(EntityCopy::keyOf(place));
    }
    const ISparseSet* links = m_components.find<Hierarchy>();
    const ISparseSet* poses = m_components.find<WorldTransform>();
    m_components.forEachWith(copy.m_components, [&](
        const ISparseSet& set,
        std::unique_ptr<ISparseSet>& into
    ) {
        if (&set != links && &set != poses) set.copyTo(into, slots, places);
    });
    return copy;
}

void Scene::addCopy(const EntityCopy& copy, const std::vector<EntityId>& entities) {
    VKM_ASSERT(entities.size() == copy.size(), "Scene::addCopy needs one entity per place of the copy");
    std::vector<uint32_t> places;
    std::vector<uint32_t> slots;
    places.reserve(entities.size());
    slots.reserve(entities.size());
    for (size_t place = 0; place < entities.size(); ++place) {
        VKM_ASSERT(isAlive(entities[place]), "Scene::addCopy called with a dead/stale entity");
        places.push_back(EntityCopy::keyOf(place));
        slots.push_back(entities[place].slot());
    }
    copy.m_components.forEachWith(m_components, [&](
        const ISparseSet& set,
        std::unique_ptr<ISparseSet>& into
    ) {
        set.copyTo(into, places, slots);
    });
}

} // namespace Vkm::Engine

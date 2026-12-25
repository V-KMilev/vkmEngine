#include "ecs/scene.h"

#include <vector>

#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/entity_copy.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"

namespace Vkm::Engine {

Scene::Scene()
    : m_environment(std::make_unique<Environment>())
    , m_physics(std::make_unique<PhysicsSettings>())
{}

Scene::~Scene() = default;

void Scene::clear() {
    m_components.clear();
    m_states.clear();
    m_entityAllocator.clear();
    *m_environment = Environment{};
    *m_physics     = PhysicsSettings{};
    ++m_epoch;
}

void Scene::copyFrom(const Scene& other) {
    m_entityAllocator = other.m_entityAllocator;
    m_components.copyFrom(other.m_components, [](const ISparseSet& set) { return set.clone(); });
    m_states.clear();
    *m_environment = *other.m_environment;
    *m_physics     = *other.m_physics;
    ++m_epoch;
}

void Scene::swap(Scene& other) noexcept {
    using std::swap;
    m_entityAllocator.swap(other.m_entityAllocator);
    m_components.swap(other.m_components);
    m_states.swap(other.m_states);
    swap(*m_environment, *other.m_environment);
    swap(*m_physics, *other.m_physics);
    ++m_epoch;
    ++other.m_epoch;
}

void Scene::destroyEntity(EntityId id) {
    assertOffPool("Scene::destroyEntity");
    if (!VKM_GUARD(isAlive(id), "Scene::destroyEntity: entity %u is dead", id.slot())) return;
    destroySubtree(id, &SlotAllocator::free);
}

void Scene::shelve(EntityId id) {
    assertOffPool("Scene::shelve");
    if (!VKM_GUARD(isAlive(id), "Scene::shelve: entity %u is dead", id.slot())) return;
    destroySubtree(id, &SlotAllocator::shelve);
}

void Scene::destroySubtree(EntityId id, LetGo letGo) {
    const Hierarchy* node = tryGet<Hierarchy>(id);
    if (!node || !node->firstChild()) {
        destroyLeaf(id, letGo);
        return;
    }
    // Children before parents. An observer may have destroyed others of the list, as a ragdoll does with its bones.
    const std::vector<EntityId> subtree = HierarchyOperations::collectSubtree(*this, id);
    for (auto it = subtree.rbegin(); it != subtree.rend(); ++it) {
        if (isAlive(*it)) destroyLeaf(*it, letGo);
    }
}

void Scene::destroyLeaf(EntityId id, LetGo letGo) {
    for (ISceneObserver* observer : m_observers) {
        observer->onEntityDestroyed(id);
    }
    HierarchyOperations::removeFromParent(*this, id);

    m_components.forEach([&](ISparseSet& set) { set.removeIfPresent(id.slot()); });
    (m_entityAllocator.*letGo)(id.key);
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

#include "ecs/prefab_instances.h"

#include <cstddef>

#include "ecs/scene.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine::Prefab {

namespace {

// A build has made it, below the root of the instance.
bool isBuiltPart(const Scene& scene, EntityId id) {
    return scene.has<PrefabEntity>(id) && !scene.has<PrefabInstance>(id);
}

} // namespace

EntityId instanceRootOf(const Scene& scene, EntityId id) {
    return HierarchyOperations::findInSelfOrAncestors<PrefabInstance>(scene, id);
}

bool isPrefabPart(const Scene& scene, EntityId id) {
    EntityId top = id;
    while (isBuiltPart(scene, top)) top = HierarchyOperations::parentOf(scene, top);
    return top != id && scene.has<PrefabInstance>(top);
}

bool isPrefabOwned(const Scene& scene, EntityId id) {
    return scene.has<PrefabInstance>(id) || isPrefabPart(scene, id);
}

InstanceEntities instanceEntities(const Scene& scene, EntityId top) {
    InstanceEntities found;
    std::vector<EntityId> walk{top};
    for (size_t i = 0; i < walk.size(); ++i) {
        const PrefabEntity* stamped = scene.tryGet<PrefabEntity>(walk[i]);
        if (stamped) found.parts.emplace(stamped->uid, walk[i]);
        HierarchyOperations::forEachChild(scene, walk[i], [&](EntityId child) {
            (isBuiltPart(scene, child) ? walk : found.added).push_back(child);
        });
    }
    return found;
}

bool isUnbuiltInstance(const Scene& scene, EntityId id) {
    return scene.has<PrefabInstance>(id) && !scene.has<PrefabEntity>(id);
}

BuiltSlots builtSlotsOf(const Scene& scene, EntityId root) {
    BuiltSlots slots;
    for (const auto& [uid, part] : instanceEntities(scene, root).parts) {
        if (part != root) slots[uid] = part.slot();
    }
    return slots;
}

} // namespace Vkm::Engine::Prefab

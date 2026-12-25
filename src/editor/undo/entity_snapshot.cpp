#include "undo/entity_snapshot.h"

#include <algorithm>
#include <vector>

#include "ecs/scene.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/references.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/script/script_component.h"
#include "io/scene/scene_component_types.h"
#include "undo/command.h"

namespace Vkm::Engine {

EntityId siblingUnder(const Scene& scene, EntityId parent, EntityId next) {
    const Hierarchy* node = scene.tryGet<Hierarchy>(next);
    return node && node->parent() == parent ? next : EntityId{};
}

SubtreeSnapshot SubtreeSnapshot::capture(const Scene& scene, EntityId root) {
    SubtreeSnapshot s;
    if (!scene.isAlive(root)) return s;
    if (const Hierarchy* node = scene.tryGet<Hierarchy>(root)) {
        s.rootParent = node->parent();
        s.rootNext   = node->nextSibling();
    }
    const EntityId owner = Prefab::instanceRootOf(scene, s.rootParent);
    if (owner) s.prefab = scene.get<PrefabInstance>(owner).source;
    s.entities = HierarchyOperations::collectSubtree(scene, root);
    s.parents.reserve(s.entities.size());
    for (const EntityId id : s.entities) {
        const bool inside = id != root;
        s.parents.push_back(inside ? HierarchyOperations::parentOf(scene, id) : EntityId{});
    }
    s.values = scene.copyEntities(s.entities);
    return s;
}

SubtreeSnapshot SubtreeSnapshot::extract(Scene& scene, EntityId root) {
    SubtreeSnapshot copy = capture(scene, root);
    scene.shelve(root);
    return copy;
}

bool SubtreeSnapshot::contains(EntityId entity) const {
    return std::find(entities.begin(), entities.end(), entity) != entities.end();
}

size_t SubtreeSnapshot::heapBytes() const {
    return capacityBytes(entities) + capacityBytes(parents) + values.heapBytes();
}

void SubtreeSnapshot::forEachScript(const std::function<void(ScriptComponent&)>& fn) {
    values.forEach<ScriptComponent>([&](size_t, ScriptComponent& script) { fn(script); });
}

namespace {

// In the snapshot's order, so that siblings keep theirs.
void linkNodes(
    Scene& scene,
    const SubtreeSnapshot& snap,
    const std::vector<EntityId>& live,
    EntityId rootParent,
    EntityId rootNext
) {
    for (size_t i = 0; i < live.size(); ++i) {
        EntityId parent = rootParent;
        if (i > 0) {
            const auto first = snap.entities.begin();
            const auto at    = std::find(first, first + i, snap.parents[i]);
            parent = at != first + i ? live[static_cast<size_t>(at - first)] : EntityId{};
        }
        if (!scene.isAlive(parent)) continue;
        const EntityId before = i == 0 ? siblingUnder(scene, parent, rootNext) : EntityId{};
        HierarchyOperations::setParent(scene, live[i], parent, before);
    }
}

} // namespace

EntityId SubtreeSnapshot::apply(Scene& scene) const {
    const auto taken = [&](EntityId id) { return scene.liveAt(id.slot()); };
    if (entities.empty() || std::any_of(entities.begin(), entities.end(), taken)) return {};

    for (size_t i = 0; i < entities.size(); ++i) {
        if (scene.revive(entities[i])) continue;
        for (size_t back = 0; back < i; ++back) scene.shelve(entities[back]);
        return {};
    }
    scene.addCopy(values, entities);
    linkNodes(scene, *this, entities, rootParent, rootNext);
    return root();
}

EntityId SubtreeSnapshot::applyCopy(Scene& scene) const {
    if (entities.empty()) return {};
    std::vector<EntityId> live(entities.size());
    for (EntityId& made : live) made = scene.createEntity();
    scene.addCopy(values, live);

    // A reference to any other entity is kept while that entity exists.
    const auto restamp = [&](EntityId& named) {
        if (!named) return;
        const auto at = std::find(entities.begin(), entities.end(), named);
        if (at != entities.end()) named = live[static_cast<size_t>(at - entities.begin())];
        else if (!scene.isAlive(named)) named = {};
    };
    for (const EntityId e : live) {
#define VKM_RESTAMP(Type, Key)                                                                   \
        if constexpr (NAMES_ENTITIES<Type>) {                                                    \
            if (Type* held = scene.tryGet<Type>(e)) References::forEach<IsEntityId>(*held, restamp); \
        }
        VKM_SCENE_COMPONENTS(VKM_RESTAMP)
#undef VKM_RESTAMP
    }

    linkNodes(scene, *this, live, rootParent, rootNext);
    return live.front();
}

} // namespace Vkm::Engine

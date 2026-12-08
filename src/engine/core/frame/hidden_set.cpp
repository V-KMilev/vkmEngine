#include "core/frame/hidden_set.h"

#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

void HiddenSet::fill(const Scene& scene, const std::vector<EntityId>& eye) {
    for (const uint32_t slot : m_marked) m_bySlot[slot] = {};
    m_marked.clear();

    scene.forEach<Hidden>([&](EntityId id, const Hidden&) { markSubtree(scene, id); });
    for (const EntityId root : eye) {
        if (scene.isAlive(root)) markSubtree(scene, root);
    }
}

void HiddenSet::markSubtree(const Scene& scene, EntityId root) {
    if (contains(root)) return;
    m_walk.clear();
    m_walk.push_back(root);
    // Breadth first, by index, as the walk grows under it.
    for (size_t i = 0; i < m_walk.size(); ++i) {
        const EntityId at = m_walk[i];
        if (at.slot() >= m_bySlot.size()) m_bySlot.resize(at.slot() + 1u);
        m_bySlot[at.slot()] = at;
        m_marked.push_back(at.slot());
        HierarchyOperations::forEachChild(scene, at, [&](EntityId child) {
            if (!contains(child)) m_walk.push_back(child);
        });
    }
}

} // namespace Vkm::Engine

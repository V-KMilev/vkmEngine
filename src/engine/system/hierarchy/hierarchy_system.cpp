#include "system/hierarchy/hierarchy_system.h"

#include <glm/glm.hpp>

#include "vkm_log/assert.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/profiler.h"
#include "core/frame_context.h"
#include "core/host_chrome.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

void HierarchySystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("HierarchySystem");
    resolve(ctx.scene);
    // What the author hides is hidden only in the editor's own view.
    static const std::vector<EntityId> s_none;
    m_hidden.fill(ctx.scene, ctx.chrome.authoring ? ctx.chrome.hiddenInView : s_none);
    ctx.hidden = &m_hidden;
}

void HierarchySystem::resolve(Scene& scene) {
    PROFILE_SCOPE("Hierarchy/ResolveWorld");
    SparseSet<Hierarchy>* hierarchies = scene.storage<Hierarchy>();
    SparseSet<WorldTransform>* worlds = scene.storage<WorldTransform>();
    const SparseSet<Transform>* transforms = scene.storage<Transform>();
    if (!hierarchies || !worlds) return;

    // The parallel part reads a parent's matrix without a check.
    const auto admit = [&](EntityId id, std::vector<EntityId>& into) {
        VKM_ASSERT(worlds->contains(id.slot()), "HierarchySystem::resolve: Hierarchy without WorldTransform");
        if (worlds->contains(id.slot())) into.push_back(id);
    };

    const uint32_t count = static_cast<uint32_t>(hierarchies->size());
    m_level.clear();
    for (uint32_t i = 0; i < count; ++i) {
        if (!hierarchies->dataAt(i).parent()) admit(scene.liveAt(hierarchies->keyAt(i)), m_level);
    }

    while (!m_level.empty()) {
        // An entity without a Transform has the identity, as in computeWorldMatrix().
        Platform::parallelFor(m_level.size(), [&](size_t i) {
            const uint32_t slot  = m_level[i].slot();
            glm::mat4&     model = worlds->get(slot).model;
            if (!transforms || !transforms->contains(slot)) {
                model = glm::mat4(1.0f);
                return;
            }
            const glm::mat4 local  = Transform::computeModelMatrix(transforms->get(slot));
            const EntityId  parent = hierarchies->get(slot).parent();
            model = parent ? worlds->get(parent.slot()).model * local : local;
        });

        m_next.clear();
        for (const EntityId node : m_level) {
            HierarchyOperations::forEachChild(scene, node, [&](EntityId child) { admit(child, m_next); });
        }
        m_level.swap(m_next);
    }
}

} // namespace Vkm::Engine
